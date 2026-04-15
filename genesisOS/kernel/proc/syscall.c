/*
 * genesisOS - System Call Interface
 * Обработчик системных вызовов через int 0x80
 * Лицензия: MIT
 *
 * BUG-DUP-02 ИСПРАВЛЕНО: Константы SYS_* теперь определены только в genesis.h
 * BUG-DUP-03 ИСПРАВЛЕНО: Удалён дублирующий диспетчер syscall_handler
 * BUG-DUP-04 ИСПРАВЛЕНО: Валидация указателей теперь в genesis.h
 * BUG-DUP-06 ИСПРАВЛЕНО: VGA-буфер используется только из drivers/vga.c
 *
 * ПРИМЕЧАНИЕ: syscall_handler() УДАЛЁН - он не регистрируется в IDT.
 * Единственная точка входа для системных вызовов - syscall_dispatch() в kernel.c
 * Этот файл оставлен для совместимости и возможных будущих расширений API
 */

#include "../../include/genesis/genesis.h"

/* ---- Внешние функции из других модулей ---- */
extern u32  process_current(void);
extern void process_exit(u32 pid, u32 code);
extern void process_sleep(u32 pid, u32 ms);
extern u32  process_create(const char *name, u32 entry, u32 stack_size);
extern int  process_kill(u32 pid);
extern volatile u32 ticks;

/* Дополнительные функции syscalls, если потребуется, будут добавлены здесь */
