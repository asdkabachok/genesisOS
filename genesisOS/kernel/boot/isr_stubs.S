/* =============================================================================
 * genesisOS — isr_stubs.S
 * Ассемблерные заглушки ISR/IRQ для x86_64 (64-bit freestanding)
 *
 * FIX (Claude Opus sandbox attempt): converted from NASM to GNU as Intel syntax.
 * Original: kernel/boot/isr_stubs.asm (NASM).
 * =============================================================================
 */

.intel_syntax noprefix

/* Импортируем C-обработчики — в GAS они по умолчанию external */
.extern isr_common_handler
.extern irq_kbd_handler
.extern irq_timer_handler
.extern irq_default_handler

/* Экспортируем все ISR/IRQ символы */
.globl isr0, isr1, isr2, isr3, isr4, isr5, isr6, isr7
.globl isr8, isr9, isr10, isr11, isr12, isr13, isr14, isr15
.globl isr16, isr17, isr18, isr19
.globl irq0, irq1, irq2, irq3, irq4, irq5, irq6, irq7
.globl irq8, irq9, irq10, irq11, irq12, irq13, irq14, irq15

.section .text, "ax", @progbits

/* =============================================================================
 * Макрос: ISR без error code
 * =============================================================================
 */
.macro ISR_NOERR num
isr\num:
    push    0             /* фиктивный error code */
    push    \num           /* номер прерывания */
    jmp     isr_common_stub
.endm

/* Макрос: ISR с error code */
.macro ISR_ERR num
isr\num:
    /* error code уже в стеке — CPU поместил его автоматически */
    push    \num
    jmp     isr_common_stub
.endm

/* Макрос: IRQ (аппаратные прерывания PIC, начиная с вектора 32) */
.macro IRQ_DEF num, vec
irq\num:
    push    0
    push    \vec
    jmp     irq_common_stub
.endm

/* ISR 0..19 */
ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19

/* IRQ0 (таймер) и IRQ1 (клавиатура) — специальные обработчики */
irq0:
    push    0
    push    32
    jmp     irq_timer_stub

irq1:
    push    0
    push    33
    jmp     irq_kbd_stub

IRQ_DEF 2,  34
IRQ_DEF 3,  35
IRQ_DEF 4,  36
IRQ_DEF 5,  37
IRQ_DEF 6,  38
IRQ_DEF 7,  39
IRQ_DEF 8,  40
IRQ_DEF 9,  41
IRQ_DEF 10, 42
IRQ_DEF 11, 43
IRQ_DEF 12, 44
IRQ_DEF 13, 45
IRQ_DEF 14, 46
IRQ_DEF 15, 47

/* =============================================================================
 * SAVE_REGS / RESTORE_REGS — сохранение полного регистрового набора
 * Порядок ДОЛЖЕН совпадать с int_frame64_t в kernel.c
 * =============================================================================
 */
.macro SAVE_REGS
    push    r15
    push    r14
    push    r13
    push    r12
    push    r11
    push    r10
    push    r9
    push    r8
    push    rbp
    push    rdi
    push    rsi
    push    rdx
    push    rcx
    push    rbx
    push    rax
.endm

.macro RESTORE_REGS
    pop     rax
    pop     rbx
    pop     rcx
    pop     rdx
    pop     rsi
    pop     rdi
    pop     rbp
    pop     r8
    pop     r9
    pop     r10
    pop     r11
    pop     r12
    pop     r13
    pop     r14
    pop     r15
.endm

/* Общий обработчик исключений CPU (ISR 0..19) */
isr_common_stub:
    SAVE_REGS

    /* Передаём указатель на стек как аргумент (int_frame64_t*) */
    mov     rdi, rsp
    call    isr_common_handler

    RESTORE_REGS

    /* Убираем int_no и error_code с вершины стека */
    add     rsp, 16
    iretq

/* Общий обработчик для аппаратных IRQ (без таймера и клавиатуры) */
irq_common_stub:
    SAVE_REGS

    mov     rdi, rsp
    call    irq_default_handler

    RESTORE_REGS
    add     rsp, 16
    iretq

/* IRQ0 — таймер */
irq_timer_stub:
    SAVE_REGS

    mov     rdi, rsp
    call    irq_timer_handler

    RESTORE_REGS
    add     rsp, 16
    iretq

/* IRQ1 — клавиатура */
irq_kbd_stub:
    SAVE_REGS

    mov     rdi, rsp
    call    irq_kbd_handler

    RESTORE_REGS
    add     rsp, 16
    iretq
.section .note.GNU-stack,"",@progbits
