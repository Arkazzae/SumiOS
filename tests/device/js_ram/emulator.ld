MEMORY {
    code (rx) : ORIGIN = 0x40370000, LENGTH = 64K
    data (rw) : ORIGIN = 0x3fca0000, LENGTH = 256K
}
ENTRY(_start)
SECTIONS {
    .text : { *(.vectors) *(.literal .literal.* .text .text.*) } > code
    .rodata : { *(.rodata .rodata.*) *(.data .data.*) . = ALIGN(4); } > data
    .bss (NOLOAD) : {
        bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(16);
        bss_end = .;
        . += 12K;
        stack_top = .;
    } > data
    /DISCARD/ : { *(.eh_frame .comment .note.*) }
}
