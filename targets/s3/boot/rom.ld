/* ESP32-S3 ROM entry points. No SDK objects or linker scripts. */
PROVIDE(rom_read = 0x40000a20);
PROVIDE(rom_write = 0x40000a14);
PROVIDE(rom_erase_sector = 0x400009fc);
PROVIDE(rom_flash_status = 0x40000a5c); /* flash_speed.c: reads one status byte */
PROVIDE(disable_i = 0x4000186c);
PROVIDE(enable_i = 0x40001878);
PROVIDE(disable_d = 0x40001884);
PROVIDE(enable_d = 0x40001890);
PROVIDE(cache_forget = 0x400016b0);
/* The cache sizes (ram_start.c): the ROM's mode calls. */
PROVIDE(config_i = 0x40001a1c);
PROVIDE(config_d = 0x40001a28);
