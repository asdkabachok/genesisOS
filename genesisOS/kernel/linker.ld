/*
 * genesisOS v2.1 - Linker Script
 * Скрипт компоновщика для 32-bit protected mode
 * Поддержка Multiboot2 (BIOS + UEFI через GRUB)
 * Лицензия: MIT
 */

OUTPUT_FORMAT("elf32-i386")
ENTRY(_start)

SECTIONS
{
    . = 1M;

    /* Multiboot2 header должен быть в первых 32KB образа */
    .multiboot2 ALIGN(8) : {
        *(.multiboot2)
    }

    /* Совместимость со старым multiboot (на случай Multiboot1 загрузчика) */
    .multiboot ALIGN(4K) : {
        *(.multiboot)
    }

    .text ALIGN(4K) : {
        *(.text.boot)
        *(.text)
        *(.text.*)
    }

    .rodata ALIGN(4K) : {
        *(.rodata)
        *(.rodata.*)
    }

    .data ALIGN(4K) : {
        *(.data)
        *(.data.*)
    }

    .bss ALIGN(4K) : {
        *(COMMON)
        *(.bss)
        *(.bss.*)
    }

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.debug*)
    }
}
