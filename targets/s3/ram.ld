ENTRY(_start)
MEMORY {
    iram (rx) : ORIGIN = 0x40380000, LENGTH = 64K
    dram (rw) : ORIGIN = 0x3fca0000, LENGTH = 128K
}
SECTIONS {
    .text : { *(.literal*) *(.text*) . = ALIGN(4); } >iram
    .data : { *(.rodata*) *(.data*) . = ALIGN(4); } >dram
    .bss (NOLOAD) : {
        bss_start = .;
        *(.bss*) *(COMMON)
        . = ALIGN(16);
        bss_end = .;
        stack_guard = .;
        . += 64;
        . += 12K;
        stack_top = .;
    } >dram
    ASSERT(ORIGIN(iram) + LENGTH(iram) - 0x6f0000 <= ORIGIN(dram), "SRAM alias")
    ASSERT(stack_top <= 0x3fcc0000, "stack outside RAM budget")
}
