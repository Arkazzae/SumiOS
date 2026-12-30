/* A program laid out as ESP-IDF lays out an application. */
ENTRY(_start)
SECTIONS {
    .flash.rodata 0x3c010020 : { *(.flash.rodata) }
    .dram0.data 0x3fc91000 : { *(.rodata* .data*) . = ALIGN(4); }
    .dram0.bss (NOLOAD) : { *(.bss*) }
    .iram0.text 0x40374000 : { *(.literal* .text*) . = ALIGN(4); }
    .rtc.data 0x50000200 : { *(.rtc.data) }
    .flash.text 0x42000020 : { *(.flash.literal .flash.text) . = ALIGN(4); }
}
rom_read = 0x40000a20;
