/* Where the closed driver lies in the system's image. It is read before
 * boot/mapped.ld and ram.ld, so that they get only the rest. What ram.list
 * keeps in RAM has been claimed by then. */
SECTIONS {
    /* The library's log lines have an address, and no place in the image.
     * Nothing reads them, see osi.h. */
    .vendor_log 0x3f000000 (INFO) : { *(.rodata_wlog*) }
    /* What a cut leaves anywhere, under the names of data.c. The RAM plan gives
     * the place, the image carries the first values behind SRAM0's code
     * (image.py). */
    .vendor_data ram_vendor_static : {
        vendor_data = .;
        *espressif/lib/lib*.a:(.data .data.* .dram1 .dram1.* .sdata .sdata.*)
        */wpa-*.o(.data .data.* .sdata .sdata.*)
        *vendor-station.c.o(.data .data.* .sdata .sdata.*)
        *vendor-osi.c.o(.data .data.* .sdata .sdata.*)
        *vendor-parts.c.o(.data .data.* .sdata .sdata.*)
        . = ALIGN(16);
        vendor_data_end = .;
    }
    .ram.vendor_bss (ram_vendor_static + SIZEOF(.vendor_data)) (NOLOAD) : {
        vendor_bss = .;
        *espressif/lib/lib*.a:(.bss .bss.* .sbss .sbss.* COMMON)
        */wpa-*.o(.bss .bss.* .sbss .sbss.* COMMON)
        *vendor-station.c.o(.bss .bss.* .sbss .sbss.* COMMON)
        *vendor-osi.c.o(.bss .bss.* .sbss .sbss.* COMMON)
        *vendor-parts.c.o(.bss .bss.* .sbss .sbss.* COMMON)
        . = ALIGN(4);
        vendor_bss_end = .;
    }
    vendor_data_load = sram0_source + ALIGN(SIZEOF(.sram0), 16);
}
