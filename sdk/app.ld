/* How an app is linked: one image that is read as data from OS_APP_DATA and run as code from
 * OS_APP_CODE, the same bytes in both views. tools/apps/build.py defines the symbols from
 * package.h, and `start`, the room it leaves for the header and the icon.
 *
 * The packer checks that .rodata and .text are consecutive in the data view
 * and writes both sections from `start` on. */

SECTIONS
{
    .rodata os_app_data + start : AT(os_app_data + start)
    {
        /* Optional SRAM copy. Its byte-addressed constants stay together. */
        __app_iram_data = .;
        *-iram.o(.rodata .rodata.*)
        . = ALIGN(4);
        __app_iram_data_end = .;
        *(.rodata .rodata.*)
        . = ALIGN(4);
    }

    /* The code follows the constants, and literals come before the code that loads them. */
    code = LOADADDR(.rodata) + SIZEOF(.rodata);
    .text code - os_app_data + os_app_code : AT(code)
    {
        /* Keep the movable literal pool adjacent to its instructions.
           Both move by the same amount, preserving L32R displacements. */
        *(EXCLUDE_FILE (*-iram.o) .literal EXCLUDE_FILE (*-iram.o) .literal.*)
        . = ALIGN(4);
        __app_iram_start = .;
        *-iram.o(.literal .literal.*)
        instructions = .;
        *-iram.o(.text .text.*)
        . = ALIGN(4);
        __app_iram_end = .;
        *(.text .text.*)
        . = ALIGN(4);
    }
    code_end = LOADADDR(.text) + SIZEOF(.text);

    /* An app keeps everything that changes in its memory. */
    .changing (NOLOAD) :
    {
        *(.data .data.* .bss .bss.* COMMON .tdata .tdata.* .tbss .tbss.*)
    }
    ASSERT(SIZEOF(.changing) == 0, "an app has no global variables, only constants")
    ASSERT(code_end - os_app_data <= os_app_size, "the app is larger than its pages")

    /* Where code ends and padding begins, so that the packer reads the instructions right. It is not
     * part of the image. */
    .xt.prop 0 : { KEEP(*(.xt.prop .xt.prop.* .gnu.linkonce.prop.*)) }

    /DISCARD/ : { *(.eh_frame .eh_frame.* .comment .note.*) }
}
