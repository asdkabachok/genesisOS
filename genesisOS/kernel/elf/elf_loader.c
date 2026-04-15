/*
 * genesisOS — ELF32/ELF64 Загрузчик для userspace
 * Загружает статически скомпонованные ELF-исполняемые файлы
 * в адресное пространство процесса через VMM.
 * Поддержка: ELF32 (i386) и ELF64 (x86_64)
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"

/* Флаги ELF сегментов */
#define PF_X  1u
#define PF_W  2u
#define PF_R  4u

/* Типы ELF */
typedef enum {
    ELF_TYPE_UNKNOWN = 0,
    ELF_TYPE_32BIT   = 1,
    ELF_TYPE_64BIT   = 2
} elf_type_t;

/* ============================================================
   Валидация ELF-заголовка (общая для 32 и 64 бит)
   ============================================================ */
int elf_validate(const u8 *data, u32 size) {
    if (size < 16) return -1;

    /* Проверяем магию: \x7FELF */
    if (data[0] != 0x7F ||
        data[1] != 'E'  ||
        data[2] != 'L'  ||
        data[3] != 'F') return -2;  /* не ELF */

    /* Определяем разрядность */
    u8 elf_class = data[4];
    if (elf_class == ELFCLASS32) {
        if (size < sizeof(elf32_hdr_t)) return -1;
        const elf32_hdr_t *hdr = (const elf32_hdr_t *)data;

        if (hdr->e_ident[5] != 1)    return -4;  /* не little-endian */
        if (hdr->e_type != ET_EXEC)   return -5;  /* не исполняемый */
        if (hdr->e_machine != EM_386 && hdr->e_machine != EM_X86_64) return -6;
        if (hdr->e_phnum == 0)       return -7;  /* нет сегментов */
        if (hdr->e_phoff + hdr->e_phnum * sizeof(elf32_phdr_t) > size)
            return -8;  /* выход за пределы файла */

        return ELF_TYPE_32BIT;

    } else if (elf_class == ELFCLASS64) {
        if (size < sizeof(elf64_hdr_t)) return -1;
        const elf64_hdr_t *hdr = (const elf64_hdr_t *)data;

        if (hdr->e_ident[5] != 1)    return -4;  /* не little-endian */
        if (hdr->e_type != ET_EXEC)   return -5;  /* не исполняемый */
        if (hdr->e_machine != EM_X86_64) return -6;  /* не x86_64 */
        if (hdr->e_phnum == 0)        return -7;  /* нет сегментов */
        if (hdr->e_phoff + hdr->e_phnum * sizeof(elf64_phdr_t) > size)
            return -8;  /* выход за пределы файла */

        return ELF_TYPE_64BIT;
    }

    return -3;  /* неизвестная разрядность */
}

/* ============================================================
   Освобождение физических страниц, выделенных для
   PT_LOAD сегментов, при ошибке загрузки.
   ============================================================ */
static void elf_unload_segments_32(vmm_ctx_t *ctx,
                                   const elf32_phdr_t *phdrs, u16 count) {
    for (u16 i = 0; i < count; i++) {
        const elf32_phdr_t *ph = &phdrs[i];
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0) continue;

        u32 vaddr_start = ph->p_vaddr & ~(PAGE_SIZE - 1);
        u32 vaddr_end   = (ph->p_vaddr + ph->p_memsz + PAGE_SIZE - 1)
                          & ~(PAGE_SIZE - 1);
        u32 addr = vaddr_start;
        while (addr < vaddr_end) {
            u32 phys = vmm_virt_to_phys(ctx, addr);
            if (phys) {
                vmm_unmap(ctx, addr);
                mm_free_page((u64)phys);
            }
            addr += PAGE_SIZE;
        }
    }
}

static void elf_unload_segments_64(vmm_ctx_t *ctx,
                                    const elf64_phdr_t *phdrs, u16 count) {
    for (u16 i = 0; i < count; i++) {
        const elf64_phdr_t *ph = &phdrs[i];
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0) continue;

        u64 vaddr_start = ph->p_vaddr & ~((u64)PAGE_SIZE - 1);
        u64 vaddr_end   = (ph->p_vaddr + ph->p_memsz + PAGE_SIZE - 1)
                          & ~((u64)PAGE_SIZE - 1);
        u64 addr = vaddr_start;
        while (addr < vaddr_end) {
            u64 phys = vmm_virt_to_phys(ctx, addr);
            if (phys) {
                vmm_unmap(ctx, addr);
                mm_free_page(phys);
            }
            addr += PAGE_SIZE;
        }
    }
}

/* ============================================================
   Загрузка ELF32 (i386)
   Возвращает 0 при успехе, отрицательное при ошибке.
   entry_out — точка входа программы
   stack_out — вершина пользовательского стека (выровнена по 16)
   ============================================================ */
int elf_load_32(vfs_node_t *file, vmm_ctx_t *ctx, u32 *entry_out, u32 *stack_out) {
    if (!file || !ctx || !entry_out || !stack_out) return -1;
    if (file->size < sizeof(elf32_hdr_t)) return -2;

    /* Читаем весь файл во временный буфер */
    u8 *buf = (u8 *)kmalloc(file->size);
    if (!buf) return -3;

    i32 rd = vfs_read(file, 0, file->size, buf);
    if (rd <= 0 || (u32)rd < sizeof(elf32_hdr_t)) {
        kfree(buf);
        return -4;
    }

    const elf32_hdr_t *hdr = (const elf32_hdr_t *)buf;
    const elf32_phdr_t *phdrs = (const elf32_phdr_t *)(buf + hdr->e_phoff);

    for (u16 i = 0; i < hdr->e_phnum; i++) {
        const elf32_phdr_t *ph = &phdrs[i];
        if (ph->p_type != PT_LOAD) continue;
        if (ph->p_memsz == 0) continue;

        /* Выравниваем на страницы */
        u32 vaddr_start = ph->p_vaddr & ~(PAGE_SIZE - 1);
        u32 vaddr_end   = (ph->p_vaddr + ph->p_memsz + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        u32 num_pages   = (vaddr_end - vaddr_start) / PAGE_SIZE;

        /* Флаги страниц */
        u32 pg_flags = PAGE_PRESENT | PAGE_USER;
        if (ph->p_flags & PF_W) pg_flags |= PAGE_RW;

        /* Маппим каждую страницу */
        for (u32 p = 0; p < num_pages; p++) {
            u32 virt = vaddr_start + p * PAGE_SIZE;
            u32 phys = mm_alloc_page();
            if (!phys) {
                elf_unload_segments_32(ctx, phdrs, i);
                kfree(buf);
                return -5;
            }
            kmemset((void *)(uintptr_t)phys, 0, PAGE_SIZE);
            vmm_map(ctx, virt, phys, pg_flags);
        }

        /* Копируем данные из файла */
        if (ph->p_filesz > 0) {
            u32 src_off = ph->p_offset;
            u32 dst_va  = ph->p_vaddr;
            u32 copy_sz = ph->p_filesz;

            if (src_off + copy_sz > (u32)rd) copy_sz = (u32)rd - src_off;

            for (u32 b = 0; b < copy_sz; b++) {
                u32 va  = dst_va + b;
                u32 pa  = vmm_virt_to_phys(ctx, va);
                if (!pa) continue;
                *((u8 *)(uintptr_t)pa) = buf[src_off + b];
            }
        }
    }

    /* Выделяем пользовательский стек */
    u32 stack_pages = 8;
    u32 stack_top   = USER_STACK_TOP;
    u32 stack_bot   = stack_top - stack_pages * PAGE_SIZE;

    for (u32 p = 0; p < stack_pages; p++) {
        u32 phys = mm_alloc_page();
        if (!phys) {
            for (u32 sp = 0; sp < p; sp++) {
                u32 va = stack_bot + sp * PAGE_SIZE;
                u32 pa = vmm_virt_to_phys(ctx, va);
                if (pa) { vmm_unmap(ctx, va); mm_free_page((u64)pa); }
            }
            elf_unload_segments_32(ctx, phdrs, hdr->e_phnum);
            kfree(buf);
            return -6;
        }
        kmemset((void *)(uintptr_t)phys, 0, PAGE_SIZE);
        vmm_map(ctx, stack_bot + p * PAGE_SIZE, phys, PAGE_PRESENT | PAGE_RW | PAGE_USER);
    }

    *entry_out = hdr->e_entry;
    *stack_out = stack_top - 16;

    kfree(buf);
    return 0;
}

/* ============================================================
   Загрузка ELF64 (x86_64)
   Возвращает 0 при успехе, отрицательное при ошибке.
   entry_out — точка входа программы (64-бит)
   stack_out — вершина пользовательского стека (64-бит)
   ============================================================ */
int elf_load_64(vfs_node_t *file, vmm_ctx_t *ctx, u64 *entry_out, u64 *stack_out) {
    if (!file || !ctx || !entry_out || !stack_out) return -1;
    if (file->size < sizeof(elf64_hdr_t)) return -2;

    /* Читаем весь файл во временный буфер */
    u8 *buf = (u8 *)kmalloc(file->size);
    if (!buf) return -3;

    i32 rd = vfs_read(file, 0, file->size, buf);
    if (rd <= 0 || (u32)rd < sizeof(elf64_hdr_t)) {
        kfree(buf);
        return -4;
    }

    const elf64_hdr_t *hdr = (const elf64_hdr_t *)buf;
    const elf64_phdr_t *phdrs = (const elf64_phdr_t *)(buf + hdr->e_phoff);

    /* Стандартная база для x86_64: 0x400000 */
    u64 base_addr = 0x400000;

    for (u16 i = 0; i < hdr->e_phnum; i++) {
        const elf64_phdr_t *ph = &phdrs[i];
        if (ph->p_type != PT_LOAD) continue;
        if (ph->p_memsz == 0) continue;

        /* Вычисляем виртуальные адреса */
        u64 vaddr_start = ph->p_vaddr;
        u64 vaddr_end   = ph->p_vaddr + ph->p_memsz;

        /* Если адрес меньше базы, используем базу (PIE executable) */
        if (vaddr_start < base_addr) vaddr_start = base_addr;
        if (vaddr_end < base_addr) vaddr_end = base_addr;

        /* Выравниваем на страницы */
        u64 page_start = vaddr_start & ~((u64)PAGE_SIZE - 1);
        u64 page_end   = (vaddr_end + PAGE_SIZE - 1) & ~((u64)PAGE_SIZE - 1);
        u64 num_pages  = (page_end - page_start) / PAGE_SIZE;

        /* Флаги страниц */
        u64 pg_flags = PAGE_PRESENT | PAGE_USER;
        if (ph->p_flags & PF_W) pg_flags |= PAGE_RW;
        if (!(ph->p_flags & PF_X)) pg_flags |= PAGE_NOEXEC;

        /* Маппим каждую страницу */
        for (u64 p = 0; p < num_pages; p++) {
            u64 virt = page_start + p * PAGE_SIZE;
            u64 phys = mm_alloc_page();
            if (!phys) {
                elf_unload_segments_64(ctx, phdrs, i);
                kfree(buf);
                return -5;
            }
            kmemset((void *)(uintptr_t)phys, 0, PAGE_SIZE);
            vmm_map(ctx, virt, phys, pg_flags);
        }

        /* Копируем данные из файла */
        if (ph->p_filesz > 0) {
            u64 src_off = ph->p_offset;
            u64 dst_va  = ph->p_vaddr;
            u64 copy_sz = ph->p_filesz;

            if (src_off + copy_sz > (u64)rd) copy_sz = (u64)rd - src_off;

            for (u64 b = 0; b < copy_sz; b++) {
                u64 va  = dst_va + b;
                u64 pa  = vmm_virt_to_phys(ctx, va);
                if (!pa) continue;
                *((u8 *)(uintptr_t)pa) = buf[src_off + b];
            }
        }
    }

    /* Выделяем пользовательский стек */
    u64 stack_pages = 8;
    u64 stack_top   = 0x00007FFFF0000000ULL /* FIX: removed C++14 digit separator */;  /* Верх стека в 64-bit user space */
    u64 stack_bot   = stack_top - stack_pages * PAGE_SIZE;

    for (u64 p = 0; p < stack_pages; p++) {
        u64 phys = mm_alloc_page();
        if (!phys) {
            for (u64 sp = 0; sp < p; sp++) {
                u64 va = stack_bot + sp * PAGE_SIZE;
                u64 pa = vmm_virt_to_phys(ctx, va);
                if (pa) { vmm_unmap(ctx, va); mm_free_page(pa); }
            }
            elf_unload_segments_64(ctx, phdrs, hdr->e_phnum);
            kfree(buf);
            return -6;
        }
        kmemset((void *)(uintptr_t)phys, 0, PAGE_SIZE);
        vmm_map(ctx, stack_bot + p * PAGE_SIZE, phys,
                  PAGE_PRESENT | PAGE_RW | PAGE_USER);
    }

    *entry_out = hdr->e_entry;
    *stack_out = stack_top - 16;

    kfree(buf);
    return 0;
}

/* ============================================================
   Универсальная функция загрузки ELF
   Определяет разрядность автоматически
   ============================================================ */
int elf_load(vfs_node_t *file, vmm_ctx_t *ctx, u64 *entry_out, u64 *stack_out) {
    if (!file || !ctx || !entry_out || !stack_out) return -1;
    if (file->size < 16) return -2;

    /* Читаем заголовок для определения типа */
    u8 header[16];
    i32 rd = vfs_read(file, 0, 16, header);
    if (rd != 16) return -4;

    int type = elf_validate(header, 16);
    if (type < 0) return type;

    if (type == ELF_TYPE_32BIT) {
        u32 entry32 = 0, stack32 = 0;
        int res = elf_load_32(file, ctx, &entry32, &stack32);
        *entry_out = entry32;
        *stack_out = stack32;
        return res;
    } else {
        return elf_load_64(file, ctx, entry_out, stack_out);
    }
}

/* ============================================================
   Запуск ELF64 процесса
   ============================================================ */
u64 elf_spawn(const char *path, const char *argv0) {
    vfs_node_t *f = vfs_open(path, 0);
    if (!f) {
        kprintf("[ELF] Файл не найден: %s\n", path);
        return 0;
    }

    /* Создаём контекст виртуальной памяти */
    vmm_ctx_t ctx = vmm_create_context();

    u64 entry = 0, user_stack = 0;
    int res = elf_load(f, &ctx, &entry, &user_stack);
    if (res != 0) {
        kprintf("[ELF] Ошибка загрузки %s: %d\n", path, res);
        vmm_destroy_context(&ctx);
        return 0;
    }

    /* Создаём процесс */
    const char *name = argv0 ? argv0 : path;
    u64 pid = process_create64(name, entry, PROC_STACK_SIZE);
    if (!pid) {
        vmm_destroy_context(&ctx);
        return 0;
    }

    /* Настраиваем VMM для процесса */
    process_t *p = process_get(pid);
    if (p) {
        p->vmm          = ctx;
        p->entry_point = (u32)entry;
        p->user_stack  = (u32)user_stack;
        p->is_usermode = true;

        /* Контекст для ring 3 (x86_64) */
        p->ctx.rip     = entry;
        p->ctx.rsp     = user_stack;
        p->ctx.rflags  = 0x202;  /* IF=1 */

        /* Сегментные регистры для 64-bit mode */
        /* FIX: segment register fields don't exist in 64-bit cpu_ctx_t.
           In long mode segment registers are effectively unused; CS/SS are
           set implicitly by the IRETQ instruction from the kernel stack frame.
           Removing these assignments does not affect correctness for 64-bit mode. */
    }

    kprintf("[ELF] Загружен %s → PID %u (entry=0x%lx)\n", path, (u32)pid, entry);
    return pid;
}
