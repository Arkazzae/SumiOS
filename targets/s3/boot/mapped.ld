/* Linked after the statement of what stays in internal RAM (resident.list)
 * and before ram.ld: every other piece of code runs from flash. Code and
 * constants share physical pages in the S3 MMU. */
SECTIONS {
    .irom 0x42100000 : {
        /* One piece that a start copies to RAM and runs there (flash_speed.c). */
        flash_moved = ABSOLUTE(.);
        *(.literal.flash_moved) *(.text.flash_moved)
        . = ALIGN(16);
        flash_moved_end = ABSOLUTE(.);
        *(.literal .literal.* .text .text.* .iram1.text .idle_vectors)
        /* The closed driver's, if it is here. ESP-IDF can keep them in RAM, for speed. */
        *(.wifi0iram .wifi0iram.* .wifirxiram .wifirxiram.* .wifiextrairam .wifiextrairam.*)
        *(.wifislpiram .wifislpiram.* .wifislprxiram .wifislprxiram.* .wifiorslpiram .wifiorslpiram.*)
        . = ALIGN(16);
    }
    .drom (0x3c100000 + SIZEOF(.irom)) : {
        *(.rodata*)
        . = ALIGN(16);
    }
    /* All of it on the data bus, for the check in flash_speed.c. */
    mapped_start = 0x3c100000;
    flash_moved_data = ABSOLUTE(mapped_start + (flash_moved - ADDR(.irom)));
    mapped_end = ABSOLUTE(ADDR(.drom) + SIZEOF(.drom));
    ASSERT(flash_moved_end - flash_moved <= 640, "flash_speed.c: more than MOVED_WORDS")
    ASSERT(SIZEOF(.irom) > 0 && SIZEOF(.drom) > 0, "missing mapped content")
    ASSERT(SIZEOF(.irom) + SIZEOF(.drom) <= 0x260000, "mapped payload outside slot")
}
