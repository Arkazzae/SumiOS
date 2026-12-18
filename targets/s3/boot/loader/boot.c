/* QEMU ESP32-S3 only. ROM has already set up SPI flash, UART0 and CPU0. */
#include "image.h"
#include "pins.h"

#define REG(addr) (*(volatile uint32_t *)(addr))

extern int rom_read(uint32_t offset, uint32_t *buffer, int32_t bytes);
extern int rom_config(uint32_t id, uint32_t size, uint32_t block, uint32_t sector,
                      uint32_t page, uint32_t mask);
extern const uint32_t *rom_flash;

static void marker(const char *text)
{
    while (*text) {
        unsigned tries = 100000;
        while (((REG(0x6000001c) >> 16) & 0x3ff) >= 64)
            if (!--tries)
                return;
        REG(0x60000000) = (uint8_t)*text++;
    }
}

uint32_t boot(void)
{
    /* End ROM flash-boot protection only. Leave unrelated watchdog bits alone. */
    REG(0x600080b0) = 0x50d83aa1;
    REG(0x60008098) &= ~(1u << 12);
    REG(0x600080b0) = 0;
    REG(0x6001f064) = 0x50d83aa1;
    REG(0x6001f048) &= ~(1u << 14);
    REG(0x6001f064) = 0;

    marker("S3:loader\n");
    /* Update the ROM's RAM descriptor for the 8 MiB emulated chip. Its
     * initial read limit may exclude RESCUE even with an 8 MiB image header. */
    if (!rom_flash || rom_config(rom_flash[0], 8u << 20, 65536, 4096, 256, 0xffff)) {
        marker("!flash-config\n");
        return 0;
    }
    uint32_t slot = choose_image(&primary_image, &rescue_image, rom_read,
                                 (uint32_t *)RAM_DATA, (uint32_t *)RAM_CODE);
    marker(slot == PRIMARY ? "S3:primary\n" : slot == RESCUE ? "S3:rescue\n" : "S3:halt\n");
    return slot ? ENTRY : 0;
}
