; genesisOS — crt0.s
; Точка входа для userspace программ
; Лицензия: MIT

section .text
global _start

; Символ _start - точка входа ELF
_start:
    ; Получаем указатель на аргументы со стека
    ; В x86_64 System V ABI:
    ; RDI = argc
    ; RSI = argv
    ; RDX = envp

    ; Сохраняем argc
    mov [argc_store], rdi

    ; Сохраняем argv
    mov [argv_store], rsi

    ; Вызываем main
    call main

    ; main возвращает код завершения в RAX
    ; Вызываем exit
    mov rdi, rax          ; статус выхода
    mov rax, 60           ; sys_exit
    syscall

hang:
    jmp hang              ; на случай, если exit не сработает

; Данные для доступа к аргументам из C
section .data
argc_store: dq 0
argv_store: dq 0

; Экспортируем для использования в libc
global __argc
global __argv
__argc: dq argc_store
__argv: dq argv_store

; Стандартные потоки
global stdin
global stdout
global stderr

section .data
stdin:  dq 0
stdout: dq 1
stderr: dq 2
