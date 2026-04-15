; GenesisOS — Boot Stub для GRUB Multiboot2 (BIOS режим)
; GRUB в BIOS режиме передаёт управление в 32-bit Protected Mode.
; Этот файл переключается в 64-bit Long Mode, затем вызывает kernel_main.
;
; Вход: 32-bit PM, eax=MB2_MAGIC, ebx=mbinfo_phys
; Выход: 64-bit LM, вызов kernel_main(u32 magic, u64 mbinfo)

; ── Multiboot2 magic constants ─────────────────────────────────────────────
MB2_MAGIC   equ 0xE85250D6
MB2_ARCH    equ 0           ; i386/x86

; ── Multiboot2 header (должен быть в первых 32KB образа) ──────────────────
section .multiboot2
align 8
mb2_header_start:
    dd MB2_MAGIC
    dd MB2_ARCH
    dd (mb2_header_end - mb2_header_start)
    dd -(MB2_MAGIC + MB2_ARCH + (mb2_header_end - mb2_header_start))
    ; Тег: framebuffer 1280x800x32
    align 8
    dw 5        ; type: framebuffer
    dw 0        ; flags
    dd 20       ; size
    dd 1280     ; width
    dd 800      ; height
    dd 32       ; bpp
    ; Тег: карта памяти
    align 8
    dw 6        ; type: mmap
    dw 0
    dd 8
    ; Конец
    align 8
    dw 0
    dw 0
    dd 8
mb2_header_end:

; ── BSS: стек ядра ─────────────────────────────────────────────────────────
section .bss
align 16
stack_bottom:
    resb 65536  ; 64KB стек ядра
stack_top:

; ── Временное хранилище аргументов (в BSS, до настройки стека) ────────────
align 4
saved_magic:  resd 1
saved_mbinfo: resd 1

; ── GDT для перехода в Long Mode ──────────────────────────────────────────
section .data
align 8
gdt64:
    ; Нулевой дескриптор
    dq 0
gdt64_code: equ $ - gdt64          ; смещение = 8
    ; 64-bit code segment: L=1, P=1, S=1, Type=0xA (execute/read)
    dq (1<<43) | (1<<44) | (1<<47) | (1<<53)
gdt64_data: equ $ - gdt64          ; смещение = 16
    ; Data segment: P=1, S=1, Type=0x2 (read/write)
    dq (1<<41) | (1<<44) | (1<<47)
gdt64_end:

gdt64_ptr:
    dw gdt64_end - gdt64 - 1   ; limit
    dd gdt64                    ; base (32-bit физический адрес)

; ── 32-bit код: переключение в Long Mode ──────────────────────────────────
[BITS 32]
section .text.boot64

global _start64
extern kernel_main
extern boot_pml4
extern boot_pdpt
extern boot_pdt

_start64:
    ; GRUB Multiboot2 BIOS: 32-bit Protected Mode
    ; eax = 0x36D76289 (multiboot2 magic)
    ; ebx = физический адрес multiboot2 info structure
    cli

    ; Сохраняем аргументы в BSS (стек GRUB ненадёжен)
    mov [saved_magic],  eax
    mov [saved_mbinfo], ebx

    ; ── 1. Очищаем page tables (PML4 + PDPT + PDT = 3 × 4096 байт) ───────
    ; PML4
    mov edi, boot_pml4
    mov ecx, 1024           ; 4096/4 = 1024 dword
    xor eax, eax
    rep stosd

    ; PDPT
    mov edi, boot_pdpt
    mov ecx, 1024
    xor eax, eax
    rep stosd

    ; PDT (2MB pages)
    mov edi, boot_pdt
    mov ecx, 1024
    xor eax, eax
    rep stosd

    ; ── 2. Настраиваем identity mapping первых 4GB через 2MB страницы ──────
    ; PML4[0] → PDPT (present + writable)
    mov eax, boot_pdpt
    or  eax, 0x3            ; P=1, RW=1
    mov [boot_pml4], eax

    ; PDPT[0] → PDT (present + writable)
    mov eax, boot_pdt
    or  eax, 0x3
    mov [boot_pdpt], eax

    ; PDT[0..511] → 2MB pages (identity map 0..1GB)
    ; Каждая запись: (i * 2MB) | PS=1 | RW=1 | P=1
    mov edi, boot_pdt
    mov eax, 0x83           ; P=1, RW=1, PS=1 (2MB page), addr=0
    mov ecx, 512
.fill_pdt:
    mov [edi], eax
    add eax, 0x200000       ; +2MB
    add edi, 8
    loop .fill_pdt

    ; ── 3. Загружаем CR3 (PML4) ────────────────────────────────────────────
    mov eax, boot_pml4
    mov cr3, eax

    ; ── 4. Включаем PAE (CR4.PAE = bit 5) ─────────────────────────────────
    mov eax, cr4
    or  eax, (1 << 5)       ; PAE
    mov cr4, eax

    ; ── 5. Устанавливаем EFER.LME (Long Mode Enable) ──────────────────────
    mov ecx, 0xC0000080     ; MSR_EFER
    rdmsr
    or  eax, (1 << 8)       ; LME = 1
    wrmsr

    ; ── 6. Включаем paging (CR0.PG = bit 31) + защита (PE уже = 1) ────────
    mov eax, cr0
    or  eax, (1 << 31)      ; PG = 1
    mov cr0, eax
    ; Теперь CPU в compatibility mode (32-bit submode of long mode)

    ; ── 7. Far jump в 64-bit code segment → активируем Long Mode ──────────
    lgdt [gdt64_ptr]
    jmp gdt64_code:_start64_long

; ── 64-bit код: настройка стека и вызов kernel_main ───────────────────────
[BITS 64]
_start64_long:
    ; Теперь в 64-bit Long Mode
    ; Настраиваем сегментные регистры
    mov ax, gdt64_data
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    ; Устанавливаем стек (16-byte aligned для x86_64 ABI)
    mov rsp, stack_top
    and rsp, ~0xF

    ; Обнуляем базовый frame pointer
    xor rbp, rbp

    ; Загружаем сохранённые аргументы
    mov edi, [saved_magic]      ; magic (32-bit → rdi)
    mov rsi, [saved_mbinfo]     ; mbinfo (64-bit → rsi, zero-extended)

    ; Направление строковых операций — вперёд
    cld

    call kernel_main

.halt:
    cli
    hlt
    jmp .halt
