/* Linked after the statement of what stays in internal RAM (resident.list)
 * and before ram.ld: every other piece of code runs from flash. Code and
 * constants share physical pages in the S3 MMU. */
SECTIONS {
    .irom 0x42100000 : {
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
    ASSERT(SIZEOF(.irom) > 0 && SIZEOF(.drom) > 0, "missing mapped content")
    ASSERT(SIZEOF(.irom) + SIZEOF(.drom) <= 0x260000, "mapped payload outside slot")
}
