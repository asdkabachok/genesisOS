/*
 * genesisOS — stubs.c
 * asm-обёртки для context switch, enter_usermode, syscall (64-bit версия)
 * Лицензия: MIT
 */

#include <stdint.h>
#include "../include/genesis/genesis.h"

/* ============================================================
   switch_context(old_ctx, new_ctx)
   Сохраняем 64-bit регистры в old_ctx, загружаем из new_ctx.
   В 64-bit SysV ABI callee-saved: RBX, RBP, R12-R15.
   RAX, RCX, RDX, RSI, RDI, R8-R11 — caller-saved (сохраняет компилятор).
   ============================================================ */
void switch_context(cpu_ctx_t *old_ctx, cpu_ctx_t *new_ctx) {
    if (old_ctx) {
        /* Сохраняем RIP: адрес метки после switch_context */
        __asm__ volatile(
            "leaq 1f(%%rip), %%rax\n\t"
            "movq %%rax, %0\n\t"
            "1:\n\t"
            : "=m"(old_ctx->rip)
            :
            : "rax"
        );
        __asm__ volatile(
            "movq %%rdi, %0\n\t"
            "movq %%rsi, %1\n\t"
            "movq %%rbp, %2\n\t"
            "movq %%rsp, %3\n\t"
            "movq %%rbx, %4\n\t"
            "movq %%rdx, %5\n\t"
            "movq %%rcx, %6\n\t"
            "movq %%rax, %7\n\t"
            "movq %%r8,  %8\n\t"
            "movq %%r9,  %9\n\t"
            "movq %%r10, %10\n\t"
            "movq %%r11, %11\n\t"
            "movq %%r12, %12\n\t"
            "movq %%r13, %13\n\t"
            "movq %%r14, %14\n\t"
            "movq %%r15, %15\n\t"
            : "=m"(old_ctx->rdi), "=m"(old_ctx->rsi),
              "=m"(old_ctx->rbp), "=m"(old_ctx->rsp),
              "=m"(old_ctx->rbx), "=m"(old_ctx->rdx),
              "=m"(old_ctx->rcx), "=m"(old_ctx->rax),
              "=m"(old_ctx->r8),  "=m"(old_ctx->r9),
              "=m"(old_ctx->r10), "=m"(old_ctx->r11),
              "=m"(old_ctx->r12), "=m"(old_ctx->r13),
              "=m"(old_ctx->r14), "=m"(old_ctx->r15)
        );
        __asm__ volatile(
            "pushfq\n\t"
            "popq %0\n\t"
            : "=m"(old_ctx->rflags)
        );
    }

    if (!new_ctx) return;

    __asm__ volatile(
        "movq %0,  %%rdi\n\t"
        "movq %1,  %%rsi\n\t"
        "movq %2,  %%rbp\n\t"
        "movq %4,  %%rbx\n\t"
        "movq %5,  %%rdx\n\t"
        "movq %6,  %%rcx\n\t"
        "movq %7,  %%rax\n\t"
        "movq %8,  %%r8\n\t"
        "movq %9,  %%r9\n\t"
        "movq %10, %%r10\n\t"
        "movq %11, %%r11\n\t"
        "movq %12, %%r12\n\t"
        "movq %13, %%r13\n\t"
        "movq %14, %%r14\n\t"
        "movq %15, %%r15\n\t"
        "movq %3,  %%rsp\n\t"  /* RSP в конце */
        :
        : "m"(new_ctx->rdi), "m"(new_ctx->rsi),
          "m"(new_ctx->rbp), "m"(new_ctx->rsp),
          "m"(new_ctx->rbx), "m"(new_ctx->rdx),
          "m"(new_ctx->rcx), "m"(new_ctx->rax),
          "m"(new_ctx->r8),  "m"(new_ctx->r9),
          "m"(new_ctx->r10), "m"(new_ctx->r11),
          "m"(new_ctx->r12), "m"(new_ctx->r13),
          "m"(new_ctx->r14), "m"(new_ctx->r15)
        : "memory"
    );

    /* Восстанавливаем RFLAGS и прыгаем на RIP */
    uint64_t rip = new_ctx->rip;
    /* BUG-003: Если rip==0 (новый процесс), прыгаем на ctx.eip (entry point).
     * Это предотвращает прыжок по нулевому адресу и #GP. */
    if (!rip) rip = (uint64_t)new_ctx->eip;
    if (!rip) return; /* защита от полностью неинициализированного контекста */
    __asm__ volatile(
        "pushq %0\n\t"   /* RFLAGS */
        "popfq\n\t"
        "jmpq *%1\n\t"
        :
        : "m"(new_ctx->rflags), "r"(rip)
    );
}

/* ============================================================
   enter_usermode(entry, user_rsp)
   Переход из ring 0 в ring 3 через IRETQ (64-bit).
   BUG-FIX: изменено u32 -> u64 для поддержки адресов выше 4GB
   ============================================================ */
void enter_usermode(u64 entry, u64 user_rsp) {
    u64 entry64 = entry;
    u64 rsp64   = user_rsp;
    __asm__ volatile(
        "cli\n\t"
        /* Устанавливаем сегменты данных ring 3 */
        "movw $0x23, %%ax\n\t"   /* user data DPL=3: 0x20 | 3 */
        "movw %%ax, %%ds\n\t"
        "movw %%ax, %%es\n\t"
        "movw %%ax, %%fs\n\t"
        "movw %%ax, %%gs\n\t"
        /* IRETQ frame: [SS, RSP, RFLAGS, CS, RIP] */
        "pushq $0x23\n\t"         /* SS user data */
        "pushq %1\n\t"            /* RSP */
        "pushfq\n\t"
        "orq  $0x200, (%%rsp)\n\t" /* IF=1 в RFLAGS */
        "pushq $0x1B\n\t"          /* CS user code: 0x18 | 3 */
        "pushq %0\n\t"             /* RIP = entry */
        "iretq\n\t"
        :
        : "r"(entry64), "r"(rsp64)
        : "rax"
    );
}

/* ============================================================
   tss_set_kernel_stack — обновить RSP0 в 64-bit TSS
   BUG-FIX: изменено u32 -> u64 для поддержки адресов выше 4GB
   ============================================================ */
extern tss_t kernel_tss;

void tss_set_kernel_stack(u64 esp0) {
    kernel_tss.rsp0 = esp0;
}

/* ============================================================
   syscall_int80_stub — обработчик int 0x80 (64-bit версия)
   В 64-bit режиме обычно используют SYSCALL/SYSRET, но int 0x80
   тоже работает через IDT. Сохраняем caller-saved регистры.
   ============================================================ */
__attribute__((naked)) void syscall_int80_stub(void) {
    __asm__ volatile(
        /* Сохраняем caller-saved регистры */
        "pushq %%r11\n\t"
        "pushq %%r10\n\t"
        "pushq %%r9\n\t"
        "pushq %%r8\n\t"
        "pushq %%rdi\n\t"
        "pushq %%rsi\n\t"
        "pushq %%rdx\n\t"
        "pushq %%rcx\n\t"
        "pushq %%rax\n\t"
        /* Передаём аргументы syscall_dispatch(num, a1, a2, a3, a4)
           Linux x86 i386 ABI: EAX=num, EBX=a1, ECX=a2, EDX=a3, ESI=a4
           SysV x86_64 ABI: RDI=arg1, RSI=arg2, RDX=arg3, RCX=arg4, R8=arg5
           ИСПРАВЛЕНИЕ: сохраняем исходные значения до перезаписи */
        "movq %%rax, %%rdi\n\t"   /* num → rdi (arg1) */
        "movq %%rbx, %%rsi\n\t"   /* a1  → rsi (arg2) */
        "movq %%rcx, %%r10\n\t"   /* сохраняем a2 (ecx) во временный r10 */
        "movq %%rdx, %%rdx\n\t"   /* a3 уже в rdx (arg3) */
        "movq %%r10, %%rcx\n\t"   /* a2 → rcx (arg4) */
        "xorq %%r8, %%r8\n\t"     /* a4 = 0 */
        "call syscall_dispatch\n\t"
        /* Результат в RAX */
        "movq %%rax, 0*8(%%rsp)\n\t"  /* сохраняем в слот RAX в стеке */
        /* Восстанавливаем */
        "popq %%rax\n\t"
        "popq %%rcx\n\t"
        "popq %%rdx\n\t"
        "popq %%rsi\n\t"
        "popq %%rdi\n\t"
        "popq %%r8\n\t"
        "popq %%r9\n\t"
        "popq %%r10\n\t"
        "popq %%r11\n\t"
        "iretq\n\t"
        :::
    );
}
