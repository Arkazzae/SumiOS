ENTRY(_start)
MEMORY {
    iram (rx) : ORIGIN = 0x40380000, LENGTH = 32K
    dram (rw) : ORIGIN = 0x3fca0000, LENGTH = 32K
}
SECTIONS {
    .text : { *(.literal*) *(.text*) . = ALIGN(4); } >iram
    .data : { *(.rodata*) *(.data*) . = ALIGN(4); } >dram
    .bss (NOLOAD) : {
        bss_start = .;
        *(.bss*) *(COMMON)
        . = ALIGN(16);
        bss_end = .;
        . += 4096;
        stack_top = .;
    } >dram
}
