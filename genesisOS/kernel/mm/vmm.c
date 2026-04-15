/*
 * genesisOS — VMM (Virtual Memory Manager) — 64-bit Long Mode
 * 4-уровневая страничная адресация: PML4 → PDPT → PD → PT
 * Для простоты используем 2MB страницы (PD Large Pages)
 * в ядровом пространстве, 4KB для userspace.
 *
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"

/* ============================================================
   Внешние зависимости
   ============================================================ */
extern u64   mm_alloc_page(void);
extern void  mm_free_page(u64 phys);  /* BUG-002: u32 → u64, поддержка адресов выше 4GB */
extern void* kmalloc(size_t sz);
extern void* kmemset(void *s, int c, size_t n);
extern void* kmemcpy(void *d, const void *s, size_t n);

/* ============================================================
   Константы страничной адресации (64-bit, 4KB страницы)
   ============================================================ */
#define PAGING_ENTRIES  512             /* Кол-во записей в каждой таблице */
#define PAGE_ADDR_MASK  0x000FFFFFFFFFF000ULL

/* Флаги PML4E/PDPTE/PDE/PTE */
#define PF_PRESENT  (1ULL << 0)
#define PF_RW       (1ULL << 1)
#define PF_USER     (1ULL << 2)
#define PF_LARGE    (1ULL << 7)  /* 2MB (в PD) или 1GB (в PDPT) страница */
#define PF_NX       (1ULL << 63) /* No-Execute (если EFER.NXE=1) */

/* ============================================================
   Получить индексы из виртуального адреса (48-bit)
   ============================================================ */
static inline u64 pml4_idx(u64 va) { return (va >> 39) & 0x1FF; }
static inline u64 pdpt_idx(u64 va) { return (va >> 30) & 0x1FF; }
static inline u64 pd_idx  (u64 va) { return (va >> 21) & 0x1FF; }
static inline u64 pt_idx  (u64 va) { return (va >> 12) & 0x1FF; }

/* ============================================================
   Ядровой PML4 (статический, identity-mapped для первых 4GB)
   ============================================================ */
static u64 kernel_pml4 [PAGING_ENTRIES] __attribute__((aligned(4096)));
static u64 kernel_pdpt [PAGING_ENTRIES] __attribute__((aligned(4096)));
static u64 kernel_pd   [PAGING_ENTRIES] __attribute__((aligned(4096)));

static bool vmm_active = false;

/* ============================================================
   vmm_init — включить страничную адресацию (уже включена GRUB/UEFI)
   Пересоздаём PML4 с корректными настройками для ядра.
   ============================================================ */
void vmm_init(void) {
    if (vmm_active) return;

    kmemset(kernel_pml4, 0, sizeof(kernel_pml4));
    kmemset(kernel_pdpt,  0, sizeof(kernel_pdpt));
    kmemset(kernel_pd,    0, sizeof(kernel_pd));

    /*
     * BUG-007: Identity-map первых 4GB через 2MB Large Pages.
     * Добавлены PDPT[1] и PDPT[2] для покрытия диапазона 1GB–3GB.
     * Это необходимо для корректной работы при RAM > 1GB и при
     * расположении стеков/структур выше 1GB.
     */

    /* Настраиваем PD: 512 × 2MB = 1GB */
    for (u32 i = 0; i < PAGING_ENTRIES; i++) {
        kernel_pd[i] = ((u64)i << 21) | PF_PRESENT | PF_RW | PF_LARGE;
    }

    /* PDPT[0] → PD (0–1GB) */
    kernel_pdpt[0] = (u64)(uintptr_t)kernel_pd | PF_PRESENT | PF_RW;

    /* PDPT[1] → PD для 1–2GB */
    static u64 pd_1gb[PAGING_ENTRIES] __attribute__((aligned(4096)));
    for (u32 i = 0; i < PAGING_ENTRIES; i++) {
        pd_1gb[i] = (0x40000000ULL + ((u64)i << 21)) | PF_PRESENT | PF_RW | PF_LARGE;
    }
    kernel_pdpt[1] = (u64)(uintptr_t)pd_1gb | PF_PRESENT | PF_RW;

    /* PDPT[2] → PD для 2–3GB */
    static u64 pd_2gb[PAGING_ENTRIES] __attribute__((aligned(4096)));
    for (u32 i = 0; i < PAGING_ENTRIES; i++) {
        pd_2gb[i] = (0x80000000ULL + ((u64)i << 21)) | PF_PRESENT | PF_RW | PF_LARGE;
    }
    kernel_pdpt[2] = (u64)(uintptr_t)pd_2gb | PF_PRESENT | PF_RW;

    /*
     * PDPT[3] → PD (3GB-4GB), включая framebuffer
     */
    static u64 fb_pd[PAGING_ENTRIES] __attribute__((aligned(4096)));
    for (u32 i = 0; i < PAGING_ENTRIES; i++) {
        fb_pd[i] = (0xC0000000ULL + ((u64)i << 21)) | PF_PRESENT | PF_RW | PF_LARGE;
    }
    kernel_pdpt[3] = (u64)(uintptr_t)fb_pd | PF_PRESENT | PF_RW;

    /* PML4[0] → PDPT */
    kernel_pml4[0] = (u64)(uintptr_t)kernel_pdpt | PF_PRESENT | PF_RW;

    /*
     * Устанавливаем новый CR3.
     * ВНИМАНИЕ: GRUB уже включил paging. Мы заменяем PML4.
     * Нужно убедиться что ядровой код продолжает быть mapped.
     */
    __asm__ volatile(
        "movq %0, %%cr3\n\t"
        :: "r"((u64)(uintptr_t)kernel_pml4)
        : "memory"
    );

    vmm_active = true;
}

/* ============================================================
   vmm_create_context — новое адресное пространство для процесса
   ============================================================ */
vmm_ctx_t vmm_create_context(void) {
    vmm_ctx_t ctx;
    ctx.pd = NULL;

    u64 phys = mm_alloc_page();
    if (!phys) return ctx;

    u64 *pml4 = (u64 *)(uintptr_t)phys;
    kmemset(pml4, 0, PAGE_SIZE);

    /* Копируем ядровые записи PML4 (верхняя половина виртуального пространства) */
    pml4[0] = kernel_pml4[0]; /* Identity-mapped ядро (0–1GB) */

    /* Используем pd как generic pointer для PML4 (переиспользуем поле) */
    ctx.pd = (u32 *)(uintptr_t)pml4;
    return ctx;
}

/* ============================================================
   vmm_clone_context — COW клон (shallow)
   ============================================================ */
vmm_ctx_t vmm_clone_context(vmm_ctx_t *src) {
    vmm_ctx_t dst = vmm_create_context();
    if (!dst.pd || !src || !src->pd) return dst;

    u64 *src_pml4 = (u64 *)(uintptr_t)src->pd;
    u64 *dst_pml4 = (u64 *)(uintptr_t)dst.pd;

    /* Копируем пользовательские PML4-записи (0..255), включая PML4[0] */
    /* BUG-009 fix: цикл начинается с i=0, а не i=1 — иначе userspace-маппинги
     * нижней половины VA (< 0x8000000000) не наследовались дочерним процессом */
    for (int i = 0; i < 256; i++) {
        dst_pml4[i] = src_pml4[i];
    }

    return dst;
}

/* ============================================================
   vmm_destroy_context
   ============================================================ */
void vmm_destroy_context(vmm_ctx_t *ctx) {
    if (!ctx || !ctx->pd) return;
    mm_free_page((u64)(uintptr_t)ctx->pd); /* BUG-002 fix: убрано усечение (u32) */
    ctx->pd = NULL;
}

/* ============================================================
   vmm_switch
   ============================================================ */
void vmm_switch(vmm_ctx_t *ctx) {
    u64 cr3;
    if (!ctx || !ctx->pd)
        cr3 = (u64)(uintptr_t)kernel_pml4;
    else
        cr3 = (u64)(uintptr_t)ctx->pd;

    __asm__ volatile("movq %0, %%cr3" :: "r"(cr3) : "memory");
}

/* ============================================================
   vmm_map — 4KB страница (создаёт PT если нужно)
   BUG-FIX: изменено u32 -> u64 для поддержки адресов выше 4GB
   ============================================================ */
void vmm_map(vmm_ctx_t *ctx, u64 virt, u64 phys, u32 flags) {
    if (!ctx || !ctx->pd) return;

    u64 va   = virt;
    u64 pa   = phys;
    u64 *pml4 = (u64 *)(uintptr_t)ctx->pd;

    u64 pf = PF_PRESENT;
    if (flags & PAGE_RW)   pf |= PF_RW;
    if (flags & PAGE_USER) pf |= PF_USER;

    /* PML4 → PDPT */
    u64 *pdpt;
    if (!(pml4[pml4_idx(va)] & PF_PRESENT)) {
        u64 p = mm_alloc_page(); if (!p) return;
        pdpt = (u64 *)(uintptr_t)p;
        kmemset(pdpt, 0, PAGE_SIZE);
        pml4[pml4_idx(va)] = p | pf;
    } else {
        pdpt = (u64 *)(uintptr_t)(pml4[pml4_idx(va)] & PAGE_ADDR_MASK);
    }

    /* PDPT → PD */
    u64 *pd;
    if (!(pdpt[pdpt_idx(va)] & PF_PRESENT)) {
        u64 p = mm_alloc_page(); if (!p) return;
        pd = (u64 *)(uintptr_t)p;
        kmemset(pd, 0, PAGE_SIZE);
        pdpt[pdpt_idx(va)] = p | pf;
    } else {
        pd = (u64 *)(uintptr_t)(pdpt[pdpt_idx(va)] & PAGE_ADDR_MASK);
        if (pdpt[pdpt_idx(va)] & PF_LARGE) return; /* 1GB page, skip */
    }

    /* PD → PT */
    u64 *pt;
    if (!(pd[pd_idx(va)] & PF_PRESENT)) {
        u64 p = mm_alloc_page(); if (!p) return;
        pt = (u64 *)(uintptr_t)p;
        kmemset(pt, 0, PAGE_SIZE);
        pd[pd_idx(va)] = p | pf;
    } else {
        if (pd[pd_idx(va)] & PF_LARGE) return; /* 2MB page, skip */
        pt = (u64 *)(uintptr_t)(pd[pd_idx(va)] & PAGE_ADDR_MASK);
    }

    pt[pt_idx(va)] = (pa & PAGE_ADDR_MASK) | pf;
    __asm__ volatile("invlpg (%0)" :: "r"(va) : "memory");
}

/* ============================================================
   vmm_unmap
   BUG-FIX: изменено u32 -> u64 для поддержки адресов выше 4GB
   ============================================================ */
void vmm_unmap(vmm_ctx_t *ctx, u64 virt) {
    if (!ctx || !ctx->pd) return;
    u64 va    = virt;
    u64 *pml4 = (u64 *)(uintptr_t)ctx->pd;

    if (!(pml4[pml4_idx(va)] & PF_PRESENT)) return;
    u64 *pdpt = (u64 *)(uintptr_t)(pml4[pml4_idx(va)] & PAGE_ADDR_MASK);

    if (!(pdpt[pdpt_idx(va)] & PF_PRESENT)) return;
    if (pdpt[pdpt_idx(va)] & PF_LARGE) return;
    u64 *pd = (u64 *)(uintptr_t)(pdpt[pdpt_idx(va)] & PAGE_ADDR_MASK);

    if (!(pd[pd_idx(va)] & PF_PRESENT)) return;
    if (pd[pd_idx(va)] & PF_LARGE) return;
    u64 *pt = (u64 *)(uintptr_t)(pd[pd_idx(va)] & PAGE_ADDR_MASK);

    pt[pt_idx(va)] = 0;
    __asm__ volatile("invlpg (%0)" :: "r"(va) : "memory");
}

/* ============================================================
   vmm_virt_to_phys
   BUG-FIX: изменено u32 -> u64 для поддержки адресов выше 4GB
   ============================================================ */
u64 vmm_virt_to_phys(vmm_ctx_t *ctx, u64 virt) {
    if (!ctx || !ctx->pd) return 0;
    u64 va    = virt;
    u64 *pml4 = (u64 *)(uintptr_t)ctx->pd;

    if (!(pml4[pml4_idx(va)] & PF_PRESENT)) return 0;
    u64 *pdpt = (u64 *)(uintptr_t)(pml4[pml4_idx(va)] & PAGE_ADDR_MASK);
    if (!(pdpt[pdpt_idx(va)] & PF_PRESENT)) return 0;
    if (pdpt[pdpt_idx(va)] & PF_LARGE)
        return (pdpt[pdpt_idx(va)] & 0xFFFFC0000000ULL) | (va & 0x3FFFFFFF);

    u64 *pd = (u64 *)(uintptr_t)(pdpt[pdpt_idx(va)] & PAGE_ADDR_MASK);
    if (!(pd[pd_idx(va)] & PF_PRESENT)) return 0;
    if (pd[pd_idx(va)] & PF_LARGE)
        return (pd[pd_idx(va)] & 0xFFFFFFE00000ULL) | (va & 0x1FFFFF);

    u64 *pt = (u64 *)(uintptr_t)(pd[pd_idx(va)] & PAGE_ADDR_MASK);
    if (!(pt[pt_idx(va)] & PF_PRESENT)) return 0;
    return (pt[pt_idx(va)] & PAGE_ADDR_MASK) | (va & 0xFFF);
}

/* ============================================================
   vmm_map_region — выделить и отобразить диапазон
   BUG-FIX: изменено u32 -> u64 для поддержки адресов выше 4GB
   ============================================================ */
int vmm_map_region(vmm_ctx_t *ctx, u64 virt, u64 size, u32 flags) {
    if (!ctx || !size) return -1;
    u64 pages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
    u64 addr  = virt & ~(PAGE_SIZE - 1);
    for (u64 i = 0; i < pages; i++) {
        u64 phys = mm_alloc_page();
        if (!phys) return -2;
        kmemset((void *)(uintptr_t)phys, 0, PAGE_SIZE);
        vmm_map(ctx, addr, phys, flags);
        addr += PAGE_SIZE;
    }
    return 0;
}
