/* The closed driver by itself, to see that it links and what it takes. The
 * addresses are those of the flash window and of internal RAM, but nothing
 * places the parts there: this image never runs. */
ENTRY(vp_entry)
MEMORY {
    iram (rx) : ORIGIN = 0x40380000, LENGTH = 0x10000
    flash (rx) : ORIGIN = 0x42000000, LENGTH = 0x200000
    dram (rw) : ORIGIN = 0x3fc98000, LENGTH = 0x40000
}
/* What boot/resident.py makes of ram.list. It claims its part of the code. */
INCLUDE vendor_ram.ld
SECTIONS {
    /* The system keeps memcpy there (boot/resident.list). */
    .iram.memory : { *vendor-memory.c.o(.literal.memcpy .text.memcpy) } >iram
    .iram.library : { *(.iram1 .iram1.* .phyiram .phyiram.* .coexiram .coexiram.*) } >iram
    .flash.text : { *(.literal .literal.* .text .text.*) } >flash
    /* ESP-IDF can keep these in RAM too, for speed. */
    .flash.fast : { *(.wifi0iram .wifi0iram.* .wifirxiram .wifirxiram.* .wifiextrairam .wifiextrairam.*) } >flash
    .flash.sleep : { *(.wifislpiram .wifislpiram.* .wifislprxiram .wifislprxiram.* .wifiorslpiram .wifiorslpiram.*) } >flash
    .flash.rodata : { *(.rodata .rodata.* .srodata*) } >flash
    /* The library's log lines. Nothing reads them, see osi.h. */
    .log (NOLOAD) : { *(.rodata_wlog*) } >flash
    /* What a cut leaves anywhere lies together, under the names of data.c: the
     * data of the libraries, of the supplicant and of ours that serve them. */
    .data : {
        vendor_data = .;
        *espressif/lib/lib*.a:(.data .data.* .dram1 .dram1.* .sdata .sdata.*)
        */wpa-*.o(.data .data.* .sdata .sdata.*)
        *vendor-station.c.o(.data .data.* .sdata .sdata.*)
        *vendor-osi.c.o(.data .data.* .sdata .sdata.*)
        *vendor-parts.c.o(.data .data.* .sdata .sdata.*)
        vendor_data_end = .;
        *(.data .data.* .dram1 .dram1.* .sdata .sdata.*)
    } >dram
    vendor_data_load = LOADADDR(.data);
    .bss (NOLOAD) : {
        vendor_bss = .;
        *espressif/lib/lib*.a:(.bss .bss.* .sbss .sbss.* COMMON)
        */wpa-*.o(.bss .bss.* .sbss .sbss.* COMMON)
        *vendor-station.c.o(.bss .bss.* .sbss .sbss.* COMMON)
        *vendor-osi.c.o(.bss .bss.* .sbss .sbss.* COMMON)
        *vendor-parts.c.o(.bss .bss.* .sbss .sbss.* COMMON)
        vendor_bss_end = .;
        *(.bss .bss.* .sbss .sbss.* COMMON)
    } >dram
    /DISCARD/ : { *(.comment) *(.xtensa.info) }
}
