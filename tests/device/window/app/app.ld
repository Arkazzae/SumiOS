/* One flash page holds the header, the code, the constants and the starting values of .data, in
 * that order. Load addresses are instruction-view addresses, so `objcopy -O binary` gives the
 * page as it is written to flash. Constants run at the data view of the same bytes. */

ENTRY(app_main)

SECTIONS
{
    .text 0x43000000 : AT(0x43000000)
    {
        KEEP(*(.app_header))
        *(.literal .literal.*)
        *(.text .text.*)
        . = ALIGN(4);
        __text_end = .;
    }

    .rodata ALIGN(__text_end, 16) - 0x06000000 : AT(ALIGN(__text_end, 16))
    {
        *(.rodata .rodata.*)
        . = ALIGN(4);
    }

    .data 0x3FCE5000 : AT(LOADADDR(.rodata) + SIZEOF(.rodata))
    {
        __data_start = .;
        *(.data .data.*)
        . = ALIGN(4);
        __data_end = .;
    }

    .bss (NOLOAD) :
    {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    }

    __data_off = LOADADDR(.data) - 0x43000000;
    __data_size = __data_end - __data_start;
    __bss_size = __bss_end - __bss_start;
    __image_size = __data_off + __data_size;

    ASSERT(__bss_end <= 0x3FCE9000, "the globals do not fit the 16 KB RAM window")
    ASSERT(__image_size <= 0x10000, "the app does not fit one 64 KB page")

    /DISCARD/ : { *(.eh_frame .eh_frame.* .comment .note.*) }
}
