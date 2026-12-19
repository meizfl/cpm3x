OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)
PHDRS {
    boot PT_LOAD FLAGS(5);
    bootdata PT_LOAD FLAGS(6);
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    . = 0x100000;
    .boot : { KEEP(*(.multiboot2)) *(.boot.text) *(.boot.rodata) } :boot
    . = ALIGN(4096);
    .boot.data : { *(.boot.data) } :bootdata
    .boot.bss (NOLOAD) : { *(.boot.bss) } :bootdata
    . = 0xffffffff80200000;
    .text : AT(ADDR(.text) - 0xffffffff80000000) { *(.text .text.*) } :text
    .rodata : AT(ADDR(.rodata) - 0xffffffff80000000) { *(.rodata .rodata.*) } :text
    . = ALIGN(4096);
    .data : AT(ADDR(.data) - 0xffffffff80000000) { *(.data .data.*) } :data
    .bss (NOLOAD) : AT(ADDR(.bss) - 0xffffffff80000000) { *(.bss .bss.*) *(COMMON) } :data
    kernel_physical_end = . - 0xffffffff80000000;
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}
