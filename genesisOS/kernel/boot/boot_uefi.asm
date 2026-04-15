; GenesisOS — UEFI Boot Stub
; Нативная UEFI загрузка без GRUB
; Лицензия: MIT

[BITS 64]

; ============================================================
; PE/COFF Header для UEFI
; ============================================================
section .header
align 16

; DOS Header
dw 'MZ'           ; e_magic
dw 0              ; e_cblp
dw 0              ; e_cp
dw 0              ; e_crlc
dw 0              ; e_cparhdr
dw 0              ; e_minalloc
dw 0xFFFF         ; e_maxalloc
dw 0              ; e_ss
dw 0              ; e_sp
dw 0              ; e_csum
dw 0              ; e_ip
dw 0              ; e_cs
dw 0              ; e_lsarlc
dw 0x80           ; e_oemid
dw 0              ; e_oeminfo
dw 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
dd 0x80           ; e_lfanew (PE header offset)

; PE Signature
db 'PE',0,0

; COFF Header
dw 0x014c         ; Machine (x86_64)
dw 1              ; NumberOfSections
dd 0              ; TimeDateStamp
dd 0              ; PointerToSymbolTable
dd 0              ; NumberOfSymbols
dw 0xF0           ; SizeOfOptionalHeader (optional header size)
dw 0x0202         ; Characteristics (executable, large address aware)

; Optional Header (PE32+)
dw 0x020b         ; Magic (PE32+)
db 14             ; MajorLinkerVersion
db 0              ; MinorLinkerVersion
dd 0              ; SizeOfCode
dd 0              ; SizeOfInitializedData
dd 0              ; SizeOfUninitializedData
dd _start64       ; AddressOfEntryPoint (относительно image base)
dd 0              ; BaseOfCode
dd 0              ; BaseOfData
dq 0x100000       ; ImageBase (1MB - typical for UEFI)
dd 0x1000         ; SectionAlignment
dd 0x200          ; FileAlignment
dw 5              ; MajorOperatingSystemVersion
dw 0              ; MinorOperatingSystemVersion
dw 0              ; MajorImageVersion
dw 0              ; MinorImageVersion
dw 5              ; MajorSubsystemVersion
dw 0              ; MinorSubsystemVersion
dd 0              ; Win32VersionValue
dd 0x10000        ; SizeOfImage (64KB)
dd 0x200          ; SizeOfHeaders
dd 0              ; CheckSum
dw 10             ; Subsystem (EFI Application)
dw 0              ; DllCharacteristics
dq 0              ; SizeOfStackReserve
dq 0              ; SizeOfStackCommit
dq 0              ; SizeOfHeapReserve
dq 0              ; SizeOfHeapCommit
dd 0              ; LoaderFlags
dd 0              ; NumberOfRvaAndSizes

; Data Directories (16 entries)
dq 0, 0           ; Export
dq 0, 0           ; Import
dq 0, 0           ; Resource
dq 0, 0           ; Exception
dq 0, 0           ; Security
dq 0, 0           ; BaseReloc
dq 0, 0           ; Debug
dq 0, 0           ; Architecture
dq 0, 0           ; GlobalPtr
dq 0, 0           ; TLSTable
dq 0, 0           ; LoadConfig
dq 0, 0           ; BoundImport
dq 0, 0           ; IAT
dq 0, 0           ; DelayImport
dq 0, 0           ; COM Descriptor
dq 0, 0           ; Reserved

; ============================================================
; Section Header (.text)
; ============================================================
section '.text' align 16
db '.text',0,0,0
dd 0              ; VirtualSize
dd 0x1000         ; VirtualAddress
dd 0              ; SizeOfRawData
dd 0              ; PointerToRawData
dd 0              ; PointerToRelocations
dd 0              ; PointerToLinenumbers
dw 0              ; NumberOfRelocations
dw 0              ; NumberOfLinenumbers
dd 0x60000020     ; Characteristics (code, executable, readable)

; ============================================================
; BSS Section (Stack и данные)
; ============================================================
section .bss align 16
align 16
stack_bottom:
    resb 65536      ; 64KB стек
stack_top:

uefi_boot_info:
    resb 256        ; Информация для ядра

; ============================================================
; Код загрузки
; ============================================================
section .text.boot64
global _start64
extern kernel_main

_start64:
    ; UEFI вызывает нас с:
    ; rdi = EFI_SYSTEM_TABLE* (в 64-bit UEFI calling convention)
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

    ; Получаем информацию о загрузке
    call get_boot_info

    ; Передаём управление ядру
    ; kernel_main(uefi_info_struct*)
    lea rdi, [uefi_boot_info]
    call kernel_main

.halt:
    cli
    hlt
    jmp .halt

; ============================================================
; Получение информации о загрузке от UEFI
; ============================================================
get_boot_info:
    push rbp
    mov rbp, rsp

    ; Получаем Boot Services
    mov rax, [sys_table]
    mov rax, [rax + 24]    ; BootServices
    mov [boot_services], rax

    ; Получаем Graphics Output Protocol
    call get_gop

    ; Получаем Simple File System Protocol
    call get_fs

    ; Получаем Memory Map
    call get_memory_map

    leave
    ret

; ============================================================
; Graphics Output Protocol
; ============================================================
get_gop:
    push rbp
    mov rbp, rsp

    ; GUID для GOP
    lea rdx, [gop_guid]
    lea rcx, [gop_ptr]
    mov rax, [boot_services]
    mov rax, [rax + 112]   ; LocateProtocol
    call rax

    cmp eax, 0
    je .gop_found

    ; GOP не найден - используем текстовый режим
    mov qword [gop_ptr], 0
    jmp .gop_done

.gop_found:
    mov rax, [gop_ptr]
    mov rax, [rax]
    mov [gop_protocol], rax

    ; Получаем текущий режим
    mov rcx, rax
    xor rdx, rdx
    mov rax, [rax + 8]     ; QueryMode
    call rax

    ; Сохраняем параметры экрана
    mov rax, [gop_ptr]
    mov rax, [rax + 32]    ; Mode
    mov eax, [rax + 8]     ; Width
    mov [screen_width], eax
    mov eax, [rax + 12]    ; Height
    mov [screen_height], eax
    mov eax, [rax + 20]    ; PixelFormat
    mov [pixel_format], eax

.gop_done:
    leave
    ret

; ============================================================
; Simple File System Protocol
; ============================================================
get_fs:
    push rbp
    mov rbp, rsp

    ; Пробуем открыть загрузочный том
    mov rcx, [image_handle]
    lea rdx, [fs_guid]
    lea r8, [fs_ptr]
    mov rax, [boot_services]
    mov rax, [rax + 112]   ; LocateProtocol
    call rax

    cmp eax, 0
    je .fs_found

    mov qword [fs_ptr], 0
    jmp .fs_done

.fs_found:
    mov rax, [fs_ptr]
    mov rax, [rax]
    mov [fs_protocol], rax

.fs_done:
    leave
    ret

; ============================================================
; Memory Map
; ============================================================
get_memory_map:
    push rbp
    mov rbp, rsp

    ; Сначала получаем размер карты памяти
    mov rbx, 0            ; MemoryMapSize = 0
    mov rdx, 0            ; DescriptorSize = 0
    mov r8, 0             ; DescriptorVersion = 0
    mov rcx, [boot_services]
    mov rax, [rcx + 48]   ; GetMemoryMap
    call rax

    ; Выделяем буфер (с запасом)
    add rbx, 4096        ; Extra space
    mov [mem_map_size], rbx
    mov [mem_desc_size], rdx
    mov [mem_desc_ver], r8

    ; Allocate pool для карты памяти
    mov rcx, 2            ; EfiBootServicesData
    mov rdx, rbx
    lea r8, [mem_map_buffer]
    mov rax, [boot_services]
    mov rax, [rax]        ; AllocatePool
    call rax

    ; Получаем реальную карту памяти
    mov rbx, [mem_map_size]
    mov rdx, [mem_desc_size]
    mov r8, [mem_desc_ver]
    lea r9, [mem_map_buffer]
    push 0                ; MapKey
    push 0                ; DescriptorSize (out)
    push 0                ; DescriptorVersion (out)
    mov rcx, [boot_services]
    mov rax, [rcx + 48]   ; GetMemoryMap
    call rax

    leave
    ret

; ============================================================
; Данные
; ============================================================
section .data
align 8

sys_table:      dq 0
image_handle:   dq 0
boot_services:  dq 0
gop_guid:       db 0x1e,0x56,0x69,0x92,0x2d,0x17,0x4e,0x49
                db 0x9f,0xd0,0x00,0x8c,0x01,0x00,0x00,0x00
gop_ptr:        dq 0
gop_protocol:   dq 0
fs_guid:        db 0x09,0x5e,0x57,0x09,0x6d,0x3f,0x11,0xd2
                db 0x8e,0x39,0x00,0xa0,0xc9,0x69,0x72,0x3b
fs_ptr:         dq 0
fs_protocol:    dq 0
screen_width:   dd 0
screen_height:  dd 0
pixel_format:   dd 0
mem_map_size:   dq 0
mem_desc_size:  dq 0
mem_desc_ver:   dq 0
mem_map_buffer: dq 0
