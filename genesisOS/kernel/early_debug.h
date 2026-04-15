/*
 * genesisOS — early_debug.h
 * Ранняя диагностика: COM1 serial log + framebuffer тест
 * Подключать ПЕРВЫМ в kernel.c (или в boot-коде)
 *
 * Использование:
 *   #include "early_debug.h"
 *   EARLY_INIT();          // в начале kernel_main
 *   COM1_LOG("boot ok\n"); // в любом месте
 *   COM1_LOGX(addr);       // напечатать hex
 *   FB_COLOR_TEST();       // залить экран цветом — проверка fb
 */

#pragma once
#include <stdint.h>

/* ── Compile-time toggles ──────────────────────────────────── */
#define DEBUG_COM1    1   /* 1 = включить COM1 serial лог       */
#define DEBUG_FB      1   /* 1 = включить ранний fb тест         */
#define DEBUG_MEMMAP  1   /* 1 = выводить карту памяти MB2       */
#define DEBUG_NVME    1   /* 1 = лог BAR0/1 NVMe на старте       */
#define DEBUG_ATA     1   /* 1 = лог ATA дисков на старте        */

/* ── PORT I/O helpers (inline — не зависят от libc) ─────────── */
static inline void _ed_outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" :: "a"(val), "Nd"(port));
}
static inline uint8_t _ed_inb(uint16_t port) {
    uint8_t val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

/* ── COM1 low-level ─────────────────────────────────────────── */
#define _COM1 0x3F8

static inline void _com1_putc(char c) {
    while (!(_ed_inb(_COM1 + 5) & 0x20));
    _ed_outb(_COM1, (uint8_t)c);
}

static inline void _com1_init(void) {
    _ed_outb(_COM1 + 1, 0x00); /* Disable interrupts         */
    _ed_outb(_COM1 + 3, 0x80); /* DLAB=1                      */
    _ed_outb(_COM1 + 0, 0x01); /* 115200 baud (divisor = 1)   */
    _ed_outb(_COM1 + 1, 0x00);
    _ed_outb(_COM1 + 3, 0x03); /* 8N1, DLAB=0                 */
    _ed_outb(_COM1 + 2, 0xC7); /* FIFO enable                 */
    _ed_outb(_COM1 + 4, 0x03); /* DTR + RTS                   */
}

static inline void _com1_puts(const char *s) {
    while (*s) {
        if (*s == '\n') _com1_putc('\r');
        _com1_putc(*s++);
    }
}

/* Печатает беззнаковое 64-bit hex (без printf/libc) */
static inline void _com1_putx64(uint64_t v) {
    const char hex[] = "0123456789ABCDEF";
    _com1_puts("0x");
    for (int i = 60; i >= 0; i -= 4)
        _com1_putc(hex[(v >> i) & 0xF]);
}

static inline void _com1_putx32(uint32_t v) {
    const char hex[] = "0123456789ABCDEF";
    _com1_puts("0x");
    for (int i = 28; i >= 0; i -= 4)
        _com1_putc(hex[(v >> i) & 0xF]);
}

static inline void _com1_putu32(uint32_t v) {
    char tmp[12]; int i = 0;
    if (!v) { _com1_puts("0"); return; }
    while (v) { tmp[i++] = '0' + v % 10; v /= 10; }
    while (i-- > 0) _com1_putc(tmp[i]);
}

/* ── Публичные макросы ─────────────────────────────────────── */

#if DEBUG_COM1
#  define COM1_INIT()       _com1_init()
#  define COM1_LOG(s)       _com1_puts(s)
#  define COM1_LOGX32(v)    do { _com1_putx32((uint32_t)(v)); _com1_putc('\n'); } while(0)
#  define COM1_LOGX64(v)    do { _com1_putx64((uint64_t)(v)); _com1_putc('\n'); } while(0)
#  define COM1_LOGU(v)      do { _com1_putu32((uint32_t)(v)); _com1_putc('\n'); } while(0)
#  define COM1_LOGKV(k,v)   do { _com1_puts(k); _com1_putx32((uint32_t)(v)); _com1_putc('\n'); } while(0)
#  define COM1_LOGKV64(k,v) do { _com1_puts(k); _com1_putx64((uint64_t)(v)); _com1_putc('\n'); } while(0)
#else
#  define COM1_INIT()       ((void)0)
#  define COM1_LOG(s)       ((void)0)
#  define COM1_LOGX32(v)    ((void)0)
#  define COM1_LOGX64(v)    ((void)0)
#  define COM1_LOGU(v)      ((void)0)
#  define COM1_LOGKV(k,v)   ((void)0)
#  define COM1_LOGKV64(k,v) ((void)0)
#endif

/* ── Ранний тест framebuffer ──────────────────────────────── */
/*
 * Заливает экран на ~200ms тремя цветами — визуальная проверка:
 *   Красный  → fb_init достиг этой точки
 *   Зелёный  → адрес fb корректный
 *   Синий    → продолжаем загрузку
 *
 * Вызывать ПОСЛЕ parse_mb2_fb() и fb_init()
 */
static inline void _fb_early_test(volatile uint32_t *fb, uint32_t w,
                                   uint32_t h, uint32_t pitch_bytes) {
    if (!fb || !w || !h) return;
    uint32_t stride = pitch_bytes / 4;

    /* Красный */
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++)
            fb[y * stride + x] = 0x00CC0000;

    /* ~100 000 пустых циклов ≈ пауза */
    for (volatile uint32_t i = 0; i < 400000; i++);

    /* Зелёный */
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++)
            fb[y * stride + x] = 0x0000AA00;

    for (volatile uint32_t i = 0; i < 400000; i++);

    /* Синий (финальный — после этого начнёт рисоваться UI) */
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++)
            fb[y * stride + x] = 0x001A237E;
}

#if DEBUG_FB
#  define FB_COLOR_TEST(fb, w, h, pitch) _fb_early_test(fb, w, h, pitch)
#else
#  define FB_COLOR_TEST(fb, w, h, pitch) ((void)0)
#endif

/* ── Карта памяти Multiboot2 ──────────────────────────────── */
/*
 * Выводит все регионы памяти из MB2 memory-map тега в COM1.
 * Вызывать после COM1_INIT(), до mm_init().
 *
 * Пример вывода:
 *   [MMAP] 0x0000000000000000  len=0x0000000000095000  type=1 (RAM)
 *   [MMAP] 0x00000000000F0000  len=0x0000000000010000  type=2 (RESERVED)
 */
typedef struct { uint32_t type; uint32_t size; } _mb2_tag_hdr;
typedef struct {
    uint32_t type; uint32_t size;
    uint32_t entry_size; uint32_t entry_version;
} _mb2_mmap_tag;
typedef struct {
    uint64_t base_addr;
    uint64_t length;
    uint32_t type;
    uint32_t reserved;
} _mb2_mmap_entry;

static inline void _dump_mb2_memmap(uint64_t mbinfo_phys) {
#if DEBUG_MEMMAP
    if (!mbinfo_phys) { COM1_LOG("[MMAP] no mbinfo\n"); return; }
    uint8_t *p   = (uint8_t *)(uintptr_t)mbinfo_phys + 8;
    uint32_t tot = *(uint32_t *)(uintptr_t)mbinfo_phys;
    uint8_t *end = (uint8_t *)(uintptr_t)mbinfo_phys + tot;
    while (p < end) {
        _mb2_tag_hdr *t = (_mb2_tag_hdr *)p;
        if (t->type == 0) break;
        if (t->type == 6) { /* memory map */
            _mb2_mmap_tag *mt = (_mb2_mmap_tag *)p;
            uint8_t *ep  = p + sizeof(_mb2_mmap_tag);
            uint8_t *eend = p + mt->size;
            uint32_t esz  = mt->entry_size ? mt->entry_size : 24;
            COM1_LOG("[MMAP] Memory regions:\n");
            while (ep + esz <= eend) {
                _mb2_mmap_entry *e = (_mb2_mmap_entry *)ep;
                COM1_LOG("  base=");  _com1_putx64(e->base_addr);
                COM1_LOG(" len=");    _com1_putx64(e->length);
                COM1_LOG(" type=");   _com1_putu32(e->type);
                COM1_LOG(e->type == 1 ? " (RAM)\n" :
                         e->type == 2 ? " (RESERVED)\n" :
                         e->type == 3 ? " (ACPI reclaimable)\n" :
                         e->type == 4 ? " (ACPI NVS)\n" :
                         e->type == 5 ? " (BAD)\n" : " (?)\n");
                ep += esz;
            }
        }
        p += (t->size + 7) & ~7u;
    }
#else
    (void)mbinfo_phys;
#endif
}

#define DUMP_MEMMAP(mbinfo) _dump_mb2_memmap((uint64_t)(uintptr_t)(mbinfo))

/* ── NVMe/ATA BAR лог ─────────────────────────────────────── */
/*
 * Использовать в nvme_init() и ata_init() для диагностики:
 *   #include "../early_debug.h"
 *   NVME_BAR_LOG(bus, dev, fn, bar0, bar1);
 */
#if DEBUG_NVME
#  define NVME_BAR_LOG(bus,dev,fn,bar0,bar1) do { \
    COM1_LOG("[NVME] PCI "); _com1_putu32(bus); COM1_LOG(":"); \
    _com1_putu32(dev); COM1_LOG("."); _com1_putu32(fn); \
    COM1_LOG("  BAR0="); _com1_putx32(bar0); \
    COM1_LOG(" BAR1="); _com1_putx32(bar1); \
    COM1_LOG("\n"); } while(0)
#else
#  define NVME_BAR_LOG(bus,dev,fn,bar0,bar1) ((void)0)
#endif

#if DEBUG_ATA
#  define ATA_DISK_LOG(idx, size_mb, model) do { \
    COM1_LOG("[ATA]  disk"); _com1_putu32(idx); \
    COM1_LOG("  size="); _com1_putu32(size_mb); COM1_LOG("MB"); \
    COM1_LOG("  model="); COM1_LOG(model); COM1_LOG("\n"); } while(0)
#else
#  define ATA_DISK_LOG(idx, size_mb, model) ((void)0)
#endif

/* ── Комбо-макрос для начала kernel_main ─────────────────── */
/*
 * EARLY_INIT(mb_magic, mb_info) — вызвать самым первым в kernel_main:
 *   1. Инициализирует COM1
 *   2. Печатает banner
 *   3. Выводит magic + mbinfo адрес
 *   4. Дампирует карту памяти
 */
#define EARLY_INIT(magic, mbinfo) do {                          \
    COM1_INIT();                                                 \
    COM1_LOG("\n\n============================\n");             \
    COM1_LOG("  genesisOS kernel_main\n");                      \
    COM1_LOG("============================\n");                  \
    COM1_LOG("[BOOT] magic=");                                   \
    _com1_putx32((uint32_t)(magic));                             \
    COM1_LOG("\n[BOOT] mbinfo=");                                \
    _com1_putx64((uint64_t)(uintptr_t)(mbinfo));                 \
    COM1_LOG("\n");                                              \
    DUMP_MEMMAP(mbinfo);                                         \
} while(0)
