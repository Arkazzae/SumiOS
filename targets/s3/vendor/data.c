#include "data.h"
#include <stdint.h>
#include <string.h>

#ifndef WORD                        /* tests/test_vendor_data.c has its own */
#define WORD(address) (*(volatile uint32_t *)(address))
#endif

extern uint8_t vendor_data[], vendor_data_end[], vendor_bss[], vendor_bss_end[];
extern const uint8_t vendor_data_load[];

/* Half of the controller is in the ROM, and its variables lie outside every
 * image: only a reset of the chip sets them. After a cut they still lead into
 * the old heap, and then the library refuses to start. Its own function for
 * this, btdm_controller_rom_data_init(), is empty. The addresses are those of
 * the ROM's own list of what its start copies and clears, in Espressif's
 * esp32s3_rev0_rom.elf at 40057348 and 40057394: sections .data_btdm, .bss_btdm,
 * .data.interface.bluetooth and .bss.interface.bluetooth. */
static const struct {
    uint32_t to, end, from;         /* from 0: zeros */
} rom[] = {
    {0x3fcef174, 0x3fcef180, 0x40057d28},
    {0x3fcef180, 0x3fcef1a4, 0},
    {0x3fcef958, 0x3fcefa14, 0x400577a8},
    {0x3fcefa14, 0x3fceffac, 0},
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
