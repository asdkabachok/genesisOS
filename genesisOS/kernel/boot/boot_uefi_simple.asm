; GenesisOS — Упрощённый UEFI Boot Stub
; Совместим с текущей сигнатурой kernel_main
; Лицензия: MIT

[BITS 64]

section .text.boot64
global _start64
extern kernel_main

; Данные UEFI
sys_table:      dq 0
image_handle:   dq 0
boot_services:  dq 0

_start64:
    ; UEFI вызывает нас с:
    ; rdi = EFI_SYSTEM_TABLE*
    ; rsi = EFI_HANDLE (ImageHandle)

    ; Сохраняем системную таблицу
    mov [sys_table], rdi
    mov [image_handle], rsi

    ; Устанавливаем стек (16-byte aligned для x86_64 ABI)
    mov rsp, stack_top
    and rsp, ~0xF

    ; Обнуляем базовый frame pointer
    xor rbp, rbp

    ; Направление строковых операций — вперёд
    cld

    ; Заполняем базовую информацию о загрузке
    call setup_boot_info

    ; Передаём управление ядру
    ; Для совместимости: kernel_main(magic, mb_info)
    ; В UEFI режиме: magic = 0 (признак UEFI), mb_info = указатель на нашу структуру
    xor eax, eax        ; magic = 0 (UEFI mode)
    lea rsi, [boot_info]
    call kernel_main

.halt:
    cli
    hlt
    jmp .halt

; ============================================================
; Настройка информации о загрузке
; ============================================================
setup_boot_info:
    push rbp
    mov rbp, rsp

    ; Инициализируем базовую структуру
    mov rax, [sys_table]
    mov [boot_info.system_table], rax

    ; Boot Services
    mov rax, [sys_table]
    mov rax, [rax + 24]    ; BootServices offset
    mov [boot_info.boot_services], rax

    ; Runtime Services
    mov rax, [sys_table]
    mov rax, [rax + 16]    ; RuntimeServices offset
    mov [boot_info.runtime_services], rax

    ; Image Handle
    mov rax, [image_handle]
    mov [boot_info.image_handle], rax

    ; Пробуем получить GOP (Graphics Output Protocol)
    call try_get_gop

    ; Устанавливаем флаг UEFI режима
    mov dword [boot_info.uefi_mode], 1

    leave
    ret

; ============================================================
; Попытка получить Graphics Output Protocol
; ============================================================
try_get_gop:
    push rbp
    mov rbp, rsp

    ; GUID для GOP
    lea rdx, [gop_guid]
    lea rcx, [gop_ptr]
    mov rax, [boot_services]
    mov rax, [rax + 112]   ; LocateProtocol
    call rax

    cmp eax, 0
    jne .gop_not_found

    ; GOP найден - получаем информацию о режиме
    mov rax, [gop_ptr]
    mov rax, [rax]         ; Dereference interface

    ; Сохраняем протокол
    mov [boot_info.gop_protocol], rax

    ; Получаем текущий режим
    mov rcx, rax
    xor rdx, rdx
    mov rax, [rax + 8]     ; QueryMode
    call rax

    ; Mode структура по адресу [gop_ptr + 32]
    mov rax, [gop_ptr]
    add rax, 32            ; Mode pointer
    mov rax, [rax]

    ; Width = [rax + 8]
    mov eax, [rax + 8]
    mov [boot_info.screen_width], eax

    ; Height = [rax + 12]
    mov rax, [gop_ptr]
    add rax, 32
    mov rax, [rax]
    mov eax, [rax + 12]
    mov [boot_info.screen_height], eax

    ; Framebuffer = [rax + 40]
    mov rax, [gop_ptr]
    add rax, 32
    mov rax, [rax]
    mov rax, [rax + 40]
    mov [boot_info.framebuffer_addr], rax

    ; Pitch = [rax + 44]
    mov rax, [gop_ptr]
    add rax, 32
    mov rax, [rax]
    mov eax, [rax + 44]
    mov [boot_info.framebuffer_pitch], eax

.gop_not_found:
    leave
    ret

; ============================================================
; Данные
; ============================================================
section .data
align 8

; GUID для Graphics Output Protocol
gop_guid:
    db 0x1e,0x56,0x69,0x92,0x2d,0x17,0x4e,0x49
    db 0x9f,0xd0,0x00,0x8c,0x01,0x00,0x00,0x00

gop_ptr: dq 0

; ============================================================
; BSS - стек и данные
; ============================================================
section .bss
align 16

stack_bottom:
    resb 65536          ; 64KB стек ядра
stack_top:

; Структура информации о загрузке (совместимая с uefi_boot_info_t из genesis.h)
boot_info:
    .system_table:       dq 0
    .boot_services:      dq 0
    .runtime_services:   dq 0
    .gop_protocol:       dq 0
    .screen_width:       dd 0
    .screen_height:      dd 0
    .pixel_format:       dd 0
    .framebuffer_addr:   dq 0
    .framebuffer_pitch: dd 0
    .memory_map:         dq 0
    .memory_map_size:    dq 0
    .memory_descriptor_size: dq 0
    .fs_protocol:        dq 0
    .image_handle:       dq 0
    .uefi_mode:          dd 1
    .reserved:           dd 0
