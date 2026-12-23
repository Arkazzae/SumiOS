/* The closed driver by itself, to see that it links and what it takes. The
 * addresses are those of the flash window and of internal RAM, but nothing
 * places the parts there: this image never runs. */
ENTRY(vp_entry)
SECTIONS {
    . = 0x42000000;
    .flash.text : { *(.literal .literal.* .text .text.*) }
    .flash.rodata : { *(.rodata .rodata.* .srodata*) }
    /* The library's log lines. Nothing reads them, see osi.h. */
    .log (NOLOAD) : { *(.rodata_wlog*) }
    . = 0x40378000;
    .vendor_vectors : { KEEP(*(.vendor_vectors)) }
    .iram.must : { *(.iram1 .iram1.* .phyiram .phyiram.* .coexiram .coexiram.*) }
    .iram.fast : { *(.wifi0iram .wifi0iram.* .wifirxiram .wifirxiram.* .wifiextrairam .wifiextrairam.*) }
    .iram.sleep : { *(.wifislpiram .wifislpiram.* .wifislprxiram .wifislprxiram.* .wifiorslpiram .wifiorslpiram.*) }
    . = 0x3fc98000;
    .data : { *(.data .data.* .dram1 .dram1.* .sdata .sdata.*) }
    .bss (NOLOAD) : { *(.bss .bss.* .sbss .sbss.* COMMON) }
    /DISCARD/ : { *(.comment) *(.xtensa.info) }
}
