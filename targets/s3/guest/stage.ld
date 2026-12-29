/* The stage: above every segment that image.c lets pass (GUEST_CODE_END) and
 * above the second stage of any ESP-IDF, on the stack that ESP-IDF's second
 * stage leaves an application with. That matters: an application gives all
 * RAM below 0x3fce9710 to its heap while it still runs on this stack
 * (heap/port/esp32s3/memory_layout.c). */
ENTRY(_stage)
rom_flash = 0x3fceffe4;
MEMORY {
    code (rwx) : ORIGIN = 0x403d0000, LENGTH = 16K
}
SECTIONS {
    .text : { KEEP(*(.text.stage)) *(.literal*) *(.text*) . = ALIGN(4); } >code
    /* Constants by the data bus, right behind the code. */
    .data (ADDR(.text) + SIZEOF(.text) - 0x6f0000) : AT(ADDR(.text) + SIZEOF(.text)) {
        *(.rodata*) *(.data*) . = ALIGN(4);
    }
    .bss (NOLOAD) : { *(.bss*) *(COMMON) }
    ASSERT(_stage == ORIGIN(code), "the stage begins with its first instruction")
    ASSERT(SIZEOF(.bss) == 0, "the stage clears no BSS")
    ASSERT(SIZEOF(.text) + SIZEOF(.data) <= LENGTH(code), "stage too long")
    stack_top = 0x3fceb710;
}
