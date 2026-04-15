/*
 * genesisOS — fork() и exec() реализация
 * fork: клонирует процесс с COW-подобным копированием страниц
 * exec: загружает ELF, заменяет адресное пространство
 * Лицензия: MIT
 */

#include "../../include/genesis/genesis.h"

/* Внешние ссылки */
extern process_t proc_table[];
extern u32 current_pid_val;
extern u8 kstacks[][PROC_STACK_SIZE];
extern volatile u32 ticks;
extern u32 _next_pid(void);  /* Глобальный генератор PID из process.c */

/* ============================================================
   fork() — создать копию текущего процесса
   ============================================================ */
u32 process_fork(void) {
    u32 parent_pid = process_current();
    process_t *parent = process_get(parent_pid);
    if (!parent) return 0;

    /* Ищем свободный слот */
    int slot = -1;
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (proc_table[i].state == PROC_UNUSED) { slot = i; break; }
    }
    if (slot == -1) return 0; /* таблица полна */

    process_t *child = &proc_table[slot];
    /* Копируем PCB родителя */
    kmemcpy(child, parent, sizeof(process_t));

    /* Назначаем новый PID — используем глобальный генератор */
    child->pid    = _next_pid();
    child->ppid   = parent_pid;
    child->state  = PROC_READY;
    child->cpu_time = 0;
    child->vruntime = parent->vruntime; /* ребёнок наследует vruntime */

    /* BUG-006: Используем namebuf для формирования имени дочернего процесса */
    char namebuf[32];
    kstrncpy(namebuf, parent->name, 28);
    namebuf[28] = '_'; namebuf[29] = 'c'; namebuf[30] = 0;
    kstrncpy(child->name, namebuf, 32);

    /* Клонируем адресное пространство */
    child->vmm = vmm_clone_context(&parent->vmm);
    if (!child->vmm.pd) {
        child->state = PROC_UNUSED;
        return 0;
    }

    /* Новый ядровый стек */
    child->stack_phys = (u64)(uintptr_t)kstacks[slot];
    /* ИСПРАВЛЕНИЕ: в 64-bit стек должен быть выровнен по 16 байт; вычитаем 8 */
    child->ctx.esp    = child->stack_phys + PROC_STACK_SIZE - 8;
    child->ctx.ebp    = child->ctx.esp;

    /*
     * Возвращаемое значение:
     * Родитель получает PID ребёнка (возврат из syscall_dispatch)
     * Ребёнок получает 0 — эмулируем через EAX контекста
     */
    child->ctx.eax = 0; /* fork() возвращает 0 ребёнку */

    /* Файловые дескрипторы — наследуем (ссылки) */
    /* fd[] скопированы выше через kmemcpy */

    child->is_waiting = false;
    child->pending_signals = 0;

    return child->pid; /* Родитель получает PID */
}

/* ============================================================
   exec() — заменить образ процесса ELF-файлом
   ============================================================ */
int process_exec(const char *path, char *const argv[], char *const envp[]) {
    (void)argv; (void)envp; /* TODO: передача аргументов через стек */

    u32 cur_pid = process_current();
    process_t *p = process_get(cur_pid);
    if (!p) return -1;

    /* Открываем файл */
    vfs_node_t *f = vfs_open(path, 0);
    if (!f) return -2; /* ENOENT */

    /* Уничтожаем старое адресное пространство */
    if (p->vmm.pd) vmm_destroy_context(&p->vmm);
    /* Освобождаем VMA */
    vm_area_t *vma = p->vma_list;
    while (vma) { vm_area_t *nx = vma->next; kfree(vma); vma = nx; }
    p->vma_list = NULL;

    /* Создаём новое адресное пространство */
    p->vmm = vmm_create_context();
    if (!p->vmm.pd) return -3;

    /* Загружаем ELF */
    u32 entry = 0, user_stack = 0;
    int res = elf_load(f, &p->vmm, &entry, &user_stack);
    if (res != 0) {
        vmm_destroy_context(&p->vmm);
        return -4;
    }

    /* Обновляем имя процесса */
    const char *basename = path;
    const char *s = path;
    while (*s) { if (*s == '/') basename = s+1; s++; }
    kstrncpy(p->name, basename, 31);

    /* Переключаем контекст на новый образ */
    p->entry_point = entry;
    p->user_stack  = user_stack;
    p->is_usermode = true;
    /* ИСПРАВЛЕНИЕ: eip/esp — алиасы для rip/rsp (64-bit). Выравниваем RSP по 16 байт */
    p->ctx.eip     = entry;
    p->ctx.esp     = (user_stack & ~(u64)0xF) - 8;
    p->ctx.eflags  = 0x202;

    /* Переключаем VMM */
    vmm_switch(&p->vmm);

    /* Прыгаем в ring 3 */
    enter_usermode(entry, user_stack);

    /* Сюда не вернёмся */
    return 0;
}

/* ============================================================
   waitpid() — ожидание завершения дочернего процесса
   ============================================================ */
int process_waitpid(u32 parent_pid, u32 child_pid, u32 *status) {
    for (;;) {
        process_t *child = process_get(child_pid);
        if (!child) {
            if (status) *status = 0xFFFFFFFFu;
            return -1; /* процесс не существует */
        }
        if (child->ppid != parent_pid) return -1;

        if (child->state == PROC_ZOMBIE) {
            u32 code = child->exit_code;
            if (status) *status = code;
            /* Убираем зомби */
            child->state = PROC_UNUSED;
            child->pid   = 0;
            return (int)child_pid;
        }

        /* Ещё жив — спим тик */
        process_sleep(parent_pid, 10);
        process_schedule();
    }
}
