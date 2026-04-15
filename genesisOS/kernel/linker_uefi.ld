/* GenesisOS — 64-bit Linker Script для нативной UEFI загрузки */
OUTPUT_FORMAT("elf64-x86-64")
OUTPUT_ARCH("x86_64")
ENTRY(_start64)

SECTIONS {
    /* Базовый адрес для UEFI приложения */
    . = 0x100000;

    /* Заголовки (будут отброшены при создании PE) */
    .header : {
        *(.header)
    } = 0

    /* Код */
    .text ALIGN(4K) : {
        *(.text.boot64)
        *(.text)
        *(.text.*)
    }

    /* Данные только для чтения */
    .rodata ALIGN(4K) : {
        *(.rodata)
        *(.rodata.*)
    }

    /* Инициализированные данные */
    .data ALIGN(4K) : {
        *(.data)
        *(.data.*)
    }

    /* BSS */
    .bss ALIGN(4K) : {
        *(COMMON)
        *(.bss)
        *(.bss.*)

        /* Резервируем место под page tables */
        . = ALIGN(4K);
        boot_pml4 = .; . += 4096;
        boot_pdpt = .; . += 4096;
        boot_pdt  = .; . += 4096;
    }

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.debug*)
    }
}
