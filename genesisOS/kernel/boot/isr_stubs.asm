; =============================================================================
; genesisOS — isr_stubs.asm
; Ассемблерные заглушки ISR/IRQ для x86_64 (64-bit freestanding)
;
; ПРИЧИНА: GCC __attribute__((interrupt)) не поддерживается в 64-bit
; freestanding режиме (ошибка: "interrupt attribute not supported in this
; configuration"). Решение — вручную реализовать все заглушки на NASM.
;
; ПРИНЦИП РАБОТЫ:
;   1. Каждая заглушка сохраняет все регистры в стек (pusha-аналог для 64-bit)
;   2. Передаёт int_no и err_code в общий обработчик isr_common_handler / irq_common_handler
;   3. Восстанавливает регистры и выполняет IRETQ
;
; СТЕК при входе в ISR (без error code):
;   [RSP+40] SS
;   [RSP+32] RSP (до прерывания)
;   [RSP+24] RFLAGS
;   [RSP+16] CS
;   [RSP+ 8] RIP
;   [RSP+ 0] ← текущий RSP
;
; СТЕК при входе в ISR (с error code):
;   [RSP+48] SS
;   [RSP+40] RSP
;   [RSP+32] RFLAGS
;   [RSP+24] CS
;   [RSP+16] RIP
;   [RSP+ 8] error_code
;   [RSP+ 0] ← текущий RSP
; =============================================================================

[BITS 64]

; Экспортируем все ISR/IRQ символы
global isr0,  isr1,  isr2,  isr3,  isr4,  isr5,  isr6,  isr7
global isr8,  isr9,  isr10, isr11, isr12, isr13, isr14, isr15
global isr16, isr17, isr18, isr19
global irq0,  irq1,  irq2,  irq3,  irq4,  irq5,  irq6,  irq7
global irq8,  irq9,  irq10, irq11, irq12, irq13, irq14, irq15

; Импортируем C-обработчики
extern isr_common_handler
extern irq_kbd_handler
extern irq_timer_handler
extern irq_default_handler

; =============================================================================
; Макрос: ISR без error code
; Помещает 0 как заглушку error code, затем номер прерывания
; =============================================================================
%macro ISR_NOERR 1
isr%1:
    push    qword 0          ; фиктивный error code
    push    qword %1         ; номер прерывания
    jmp     isr_common_stub
%endmacro

; =============================================================================
; Макрос: ISR с error code (CPU уже положил его в стек)
; =============================================================================
%macro ISR_ERR 1
isr%1:
    ; error code уже в стеке — CPU поместил его автоматически
    push    qword %1         ; номер прерывания
    jmp     isr_common_stub
%endmacro

; =============================================================================
; Макрос: IRQ (аппаратные прерывания PIC, начиная с вектора 32)
; =============================================================================
%macro IRQ_DEF 2
irq%1:
    push    qword 0          ; фиктивный error code
    push    qword %2         ; вектор IDT (32 + irq_num)
    jmp     irq_common_stub
%endmacro

; =============================================================================
; Определяем ISR 0..19
; Без error code: 0-7, 9, 15, 16, 18, 19
; С error code:   8, 10, 11, 12, 13, 14, 17
; =============================================================================
ISR_NOERR 0    ; #DE — Division Error
ISR_NOERR 1    ; #DB — Debug
ISR_NOERR 2    ; NMI — Non-Maskable Interrupt
ISR_NOERR 3    ; #BP — Breakpoint
ISR_NOERR 4    ; #OF — Overflow
ISR_NOERR 5    ; #BR — Bound Range Exceeded
ISR_NOERR 6    ; #UD — Invalid Opcode
ISR_NOERR 7    ; #NM — Device Not Available
ISR_ERR   8    ; #DF — Double Fault (error code = 0 всегда, но CPU всё равно кладёт)
ISR_NOERR 9    ; Coprocessor Segment Overrun (устарело)
ISR_ERR   10   ; #TS — Invalid TSS
ISR_ERR   11   ; #NP — Segment Not Present
ISR_ERR   12   ; #SS — Stack-Segment Fault
ISR_ERR   13   ; #GP — General Protection Fault
ISR_ERR   14   ; #PF — Page Fault
ISR_NOERR 15   ; Reserved
ISR_NOERR 16   ; #MF — x87 Floating-Point Exception
ISR_ERR   17   ; #AC — Alignment Check
ISR_NOERR 18   ; #MC — Machine Check
ISR_NOERR 19   ; #XM — SIMD Floating-Point Exception

; =============================================================================
; Определяем IRQ 0..15 (векторы IDT 32..47)
; =============================================================================
; IRQ0 (таймер) и IRQ1 (клавиатура) — специальные обработчики в C
irq0:
    push    qword 0
    push    qword 32         ; вектор 32 = IRQ0
    jmp     irq_timer_stub

irq1:
    push    qword 0
    push    qword 33         ; вектор 33 = IRQ1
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

; =============================================================================
; Макрос: сохранить все регистры (callee + caller-saved для полного дампа)
; Порядок ДОЛЖЕН совпадать с int_frame64_t в kernel.c !
; =============================================================================
%macro SAVE_REGS 0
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
%endmacro

%macro RESTORE_REGS 0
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
%endmacro

; =============================================================================
; isr_common_stub — общая точка входа для исключений CPU (ISR 0..19)
;
; Стек при входе сюда (после push int_no):
;   [RSP+00]  int_no     (наш push)
;   [RSP+08]  error_code (наш push 0 или CPU error code)
;     --- это неверно: порядок зависит от того, был ли error code ---
;
; Реальный порядок (стек растёт вниз):
; После ISR_NOERR (push 0; push N; jmp):
;   RSP+0:  int_no
;   RSP+8:  0 (fake error)
;   RSP+16: RIP (CPU)
;   RSP+24: CS
;   RSP+32: RFLAGS
;   RSP+40: RSP (user)
;   RSP+48: SS
;
; После ISR_ERR (push N; jmp):
;   RSP+0:  int_no
;   RSP+8:  error_code (CPU)
;   RSP+16: RIP
;   RSP+24: CS
;   RSP+32: RFLAGS
;   RSP+40: RSP
;   RSP+48: SS
; =============================================================================
isr_common_stub:
    SAVE_REGS

    ; Передаём указатель на стек как аргумент (int_frame64_t*)
    ; В x86_64 SysV ABI первый аргумент — RDI
    mov     rdi, rsp
    call    isr_common_handler

    RESTORE_REGS

    ; Убираем int_no и error_code с вершины стека
    add     rsp, 16
    iretq

; =============================================================================
; irq_common_stub — общая точка входа для аппаратных IRQ (без таймера и клавиатуры)
; =============================================================================
irq_common_stub:
    SAVE_REGS

    mov     rdi, rsp
    call    irq_default_handler

    RESTORE_REGS
    add     rsp, 16
    iretq

; =============================================================================
; irq_timer_stub — IRQ0 таймер
; =============================================================================
irq_timer_stub:
    SAVE_REGS

    mov     rdi, rsp
    call    irq_timer_handler

    RESTORE_REGS
    add     rsp, 16
    iretq

; =============================================================================
; irq_kbd_stub — IRQ1 клавиатура
; =============================================================================
irq_kbd_stub:
    SAVE_REGS

    mov     rdi, rsp
    call    irq_kbd_handler

    RESTORE_REGS
    add     rsp, 16
    iretq
