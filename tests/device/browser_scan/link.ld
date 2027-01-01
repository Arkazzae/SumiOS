/* What QEMU's esp32s3 machine has. */
MEMORY { code : ORIGIN = 0x40370000, LENGTH = 256K  data : ORIGIN = 0x3fc80000, LENGTH = 1472K }
ENTRY(_start)
SECTIONS
{
    .text : { *(.vectors) *(.literal .literal.* .text .text.*) } > code
    .rodata : { *(.rodata .rodata.*) } > data
    .data : { *(.data .data.*) . = ALIGN(4); } > data
    .bss (NOLOAD) : { bss_start = .; *(.bss .bss.* COMMON) . = ALIGN(16); bss_end = .; } > data
    .stack (NOLOAD) : { . = ALIGN(16); stack_low = .; . += 65536; stack_top = .; . += 4096; fault_stack = .; } > data
    /DISCARD/ : { *(.eh_frame .comment .note.*) }
}
