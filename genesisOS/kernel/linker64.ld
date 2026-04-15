/* GenesisOS Redux — 64-bit Linker Script для UEFI/GRUB */
OUTPUT_FORMAT("elf64-x86-64")
ENTRY(_start64)

SECTIONS {
    /* Базовый адрес 2MB — выше первого мегабайта, стандарт для ядер */
    . = 0x200000;

    /* Multiboot2 header — должен быть в первых 32KB образа */
    .multiboot2 ALIGN(8) : { *(.multiboot2) }

    .text ALIGN(4K) : {
        *(.text.boot64) /* long mode entry point — первым! */
        *(.text)
        *(.text.*)
    }

    .rodata ALIGN(4K) : { *(.rodata) *(.rodata.*) }

    .data ALIGN(4K) : { *(.data) *(.data.*) }

    .bss ALIGN(4K) : {
        *(COMMON)
        *(.bss) *(.bss.*)

        /* Резервируем место под page tables */
        . = ALIGN(4K);
        boot_pml4 = .; . += 4096;
        boot_pdpt = .; . += 4096;
        boot_pdt  = .; . += 4096;
    }

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.debug*) }

    /* FIX: _kernel_end symbol - marks end of kernel image in memory.
       Used by kernel.c heap allocator to know where heap can start safely. */
    . = ALIGN(4K);
    _kernel_end = .;
}
