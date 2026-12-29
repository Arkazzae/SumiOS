ENTRY(_start)
SECTIONS {
    /* Keep startup literals at zero even when an archive brings its own pools. */
    .text : { *(.text.boot) *(.literal*) *(.text*) *(.iram1.text) *(.idle_vectors) . = ALIGN(4); } >iram
    ASSERT(_start == ORIGIN(iram) + 12, "unexpected startup literal pool")
    .data : { KEEP(*(.mapped)) *(.rodata*) *(.data*) . = ALIGN(4); } >dram
    .bss ALIGN(16) (NOLOAD) : {
        bss_start = .;
        /* An image without a plan has the Portal's memory over the player's,
         * as the plan does, and ram_portal.c brings what is missing. */
        . = ALIGN(16);
        PROVIDE(ram_portal_net = .);
        /* idle.S names it. CPU1 never runs in an image without a plan. */
        PROVIDE(ram_core1 = .);
        *playback.c*.o(.bss.work) KEEP(*(.bss.ram_portal_rest))
        *(.bss*) *(COMMON)
        /* A watchpoint covers 64 bytes on a 64-byte boundary (guard.c). */
        . = ALIGN(64);
        bss_end = .;
        stack_guard = .;
        . += 64;
        . += 12K;
        stack_top = .;
    } >dram
    ASSERT(ORIGIN(iram) + LENGTH(iram) - 0x6f0000 <= ORIGIN(dram), "SRAM alias")
    /* What the loader takes (boot/loader/image.c). */
    ASSERT(ORIGIN(dram) <= 0x3fca0000 && ORIGIN(dram) % 64 == 0, "data address the loader refuses")
    ASSERT(stack_guard % 64 == 0, "stack guard not aligned for its watchpoint")
    ASSERT(stack_top <= ORIGIN(dram) + LENGTH(dram), "stack outside RAM budget")
    /* All copies finish before the loader jumps. BSS and stack can
     * reclaim it once start.S has changed stacks and discarded the caller. */
    ASSERT(SIZEOF(.data) <= 64K, "resident data exceeds staging budget")
    ASSERT(ORIGIN(dram) + LENGTH(dram) <= 0x3fce7000, "ROM and ABI storage")
}
