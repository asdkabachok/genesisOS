/* GenesisOS — 64-bit Boot Stub для GRUB Multiboot2 + UEFI
 * GRUB в UEFI режиме передаёт управление уже в long mode (64-bit)
 * Этот файл: устанавливает стек, сохраняет multiboot info, вызывает kernel_main
 *
 * FIX (Claude Opus sandbox attempt): converted from NASM Intel to GNU as Intel.
 * Original: kernel/boot/boot64.asm (NASM syntax)
 */

.intel_syntax noprefix

.equ MB2_MAGIC, 0xE85250D6
.equ MB2_ARCH,  0              /* i386/x86 */

.section .multiboot2, "a", @progbits
.balign 8

mb2_header_start:
    .long MB2_MAGIC
    .long MB2_ARCH
    .long (mb2_header_end - mb2_header_start)
    .long -(MB2_MAGIC + MB2_ARCH + (mb2_header_end - mb2_header_start))

    /* Тег: framebuffer 1280x800x32 */
    .balign 8
    .word 5        /* type: framebuffer */
    .word 0        /* flags */
    .long 20       /* size */
    .long 1280     /* width */
    .long 800      /* height */
    .long 32       /* bpp */

    /* Тег: карта памяти */
    .balign 8
    .word 6        /* type: mmap */
    .word 0
    .long 8

    /* Конец */
    .balign 8
    .word 0
    .word 0
    .long 8

mb2_header_end:

.section .bss, "aw", @nobits
.balign 16
stack_bottom:
    .skip 65536    /* 64KB стек ядра */
stack_top:

.section .text.boot64, "ax", @progbits

.globl _start64

_start64:
    /* GRUB через UEFI: мы уже в 64-bit long mode
     * rax = 0x36D76289 (multiboot2 magic)
     * rbx = физический адрес multiboot2 info structure
     */

    cli

    /* Устанавливаем стек (16-byte aligned для x86_64 ABI) */
    lea rsp, [rip + stack_top]
    and rsp, -16   /* выравнивание: -16 = ~0xF в двоичном дополнении */

    /* Обнуляем базовый frame pointer */
    xor rbp, rbp

    /* Передаём аргументы в kernel_main(u32 magic, u64 mbinfo)
     * x86_64 SysV ABI: первые 6 аргументов — rdi, rsi, rdx, rcx, r8, r9
     */
    mov edi, eax    /* magic (32-bit, zero-extended) */
    mov rsi, rbx    /* mbinfo pointer (64-bit) */

    /* Направление строковых операций — вперёд */
    cld

    call kernel_main

.Lhalt:
    cli
    hlt
    jmp .Lhalt
.section .note.GNU-stack,"",@progbits
