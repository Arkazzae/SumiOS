ENTRY(_start)
rom_read = 0x40000a20;
rom_config = 0x40000a50;
rom_flash = 0x3fceffe4;
MEMORY {
    menu (rw) : ORIGIN = 0x3fcc0000, LENGTH = 32K
    iram (rx) : ORIGIN = 0x403cb700, LENGTH = 28K
    dram (rw) : ORIGIN = 0x3fce2700, LENGTH = 20K
}
SECTIONS {
    .text : { *(.literal*) *(.text*) . = ALIGN(4); } >iram
    .data : { *(.rodata*) *(.data*) . = ALIGN(4); } >dram
    .bss (NOLOAD) : {
        menu_begin = .;
        *(.bss*) *(COMMON)
        . = ALIGN(4);
        menu_end = .;
    } >menu
    stack_top = ORIGIN(dram) + LENGTH(dram);
    ASSERT(menu_end <= ORIGIN(iram) - 0x6f0000, "menu overlaps loader")
    ASSERT(SIZEOF(.data) <= LENGTH(dram) - 12K, "insufficient boot stack")
    ASSERT(ORIGIN(iram) - 0x6f0000 >= 0x3fcc0000, "overlaps staged image")
    ASSERT(ORIGIN(iram) + LENGTH(iram) - 0x6f0000 <= ORIGIN(dram), "SRAM alias")
}
