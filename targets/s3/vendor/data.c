#include "data.h"
#include <stdint.h>
#include <string.h>

#ifndef WORD                        /* tests/test_vendor_data.c has its own */
#define WORD(address) (*(volatile uint32_t *)(address))
#endif

extern uint8_t vendor_data[], vendor_data_end[], vendor_bss[], vendor_bss_end[];
extern const uint8_t vendor_data_load[];

/* Half of the libraries is in the ROM, and its variables lie outside every
 * image. The chip's start sets them, by the ROM's lists at 40057354 and 400575d4
 * (Espressif's esp32s3_rev0_rom.elf), and nothing after it: a driver that was cut
 * off has left them leading into the old heap. Then Bluetooth's controller
 * refuses to start, and Wi-Fi's start faults.
 *
 * Even the chip's start leaves out .data_btdm and .bss_btdm. The ROM has a
 * function for those, btdm_controller_rom_data_init() at 40006f10, but the
 * library brings an empty one of the same name, and the linker takes it.
 *
 * Between the ranges lie variables of the system: the UART's, the flash's, the
 * caches' and newlib's. */
static const struct {
    uint32_t to, end, from;         /* from 0: zeros */
} rom[] = {
    {0x3fcef174, 0x3fcef180, 0x40057d28},   /* .data_btdm */
    {0x3fcef180, 0x3fcef1a4, 0},            /* .bss_btdm */
    {0x3fcef1a4, 0x3fcef308, 0x40057d34},   /* .data_coexist_rom, _net80211_rom, _pp_rom */
    {0x3fcef308, 0x3fcef3d4, 0},            /* .bss_pp_rom */
    {0x3fcef3d4, 0x3fcef66c, 0x40057e98},   /* .data_phyrom */
    {0x3fcef81c, 0x3fcef958, 0},            /* .bss.interface.rom_phy, coexist, net80211, pp */
    {0x3fcef958, 0x3fcefa14, 0x400577a8},   /* .data.interface.bluetooth */
    {0x3fcefa14, 0x3fceffac, 0},            /* .bss.interface.bluetooth */
};

/* By words: the ROM gives nothing smaller on this bus. */
static void rom_load(void)
{
    for (unsigned i = 0; i < sizeof rom / sizeof *rom; ++i)
        for (uint32_t at = 0; at < rom[i].end - rom[i].to; at += 4)
            WORD(rom[i].to + at) = rom[i].from ? WORD(rom[i].from + at) : 0;
}

void vd_load(void)
{
    memcpy(vendor_data, vendor_data_load, (size_t)(vendor_data_end - vendor_data));
    memset(vendor_bss, 0, (size_t)(vendor_bss_end - vendor_bss));
    rom_load();
}
