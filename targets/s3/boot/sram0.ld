/* Where the start finds what belongs in SRAM0 (ram_start.c): image.py puts
 * those bytes into the mapped payload, behind the constants. Linked into an
 * image with a RAM plan, after mapped.ld. */
SECTIONS {
    sram0_source = ABSOLUTE(ADDR(.drom) + SIZEOF(.drom));
    sram0_start = ABSOLUTE(ADDR(.sram0));
    sram0_end = ABSOLUTE(ADDR(.sram0) + SIZEOF(.sram0));
}
