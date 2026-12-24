/* The ROM's radio variables before a start (vendor/data.c), in a model of
 * its last 4 KB of RAM. The libraries' own part needs a linker script: the
 * lab's CPU model runs it. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../../tests/test.h"

static volatile uint32_t *word(uint32_t at);
#define WORD(address) (*word(address))
#include "../vendor/data.c"

uint8_t vendor_data[4], vendor_data_end[4], vendor_bss[4], vendor_bss_end[4];
const uint8_t vendor_data_load[4];

enum { RAM = 0x3fcef000 };
/* Where the ROM has the first values: behind its code, with nothing but data. */
enum { OPTIONS = 0x400577a8, OLDER = 0x40057d28, COEXIST = 0x40057d34, PHY = 0x40057e98, END = 0x40060000 };
static const uint32_t OTHERS = 0xa5a5a5a5;
static uint32_t ram[1024], source;

static volatile uint32_t *word(uint32_t at)
{
    CHECK_EQ(at % 4, 0);
    if (at >= RAM && at < RAM + sizeof ram)
        return &ram[(at - RAM) / 4];
    CHECK(at >= OPTIONS && at < END);
    source = at;
    return &source;
}

/* esp32s3.rom.ld and the ROM's ELF. */
static uint32_t now(uint32_t at) { return ram[(at - RAM) / 4]; }

int main(void)
{
    for (unsigned i = 0; i < 1024; ++i)
        ram[i] = OTHERS;
    rom_load();
    CHECK_EQ(now(0x3fceffa0), 0);           /* btdm_env_p, the first that stops a start */
    CHECK_EQ(now(0x3fceff60), 0);           /* r_osi_funcs_p */
    CHECK_EQ(now(0x3fcefa14), 0);           /* vshci_state, the first of its section */
    CHECK_EQ(now(0x3fceffa8), 0);           /* bt_rf_coex_cfg_p, the last */
    CHECK_EQ(now(0x3fcef180), 0);
    CHECK_EQ(now(0x3fcef1a0), 0);
    CHECK_EQ(now(0x3fcef958), OPTIONS);     /* sdk_cfg_priv_opts */
    CHECK_EQ(now(0x3fcefa10), OPTIONS + 184);
    CHECK_EQ(now(0x3fcef174), OLDER);
    CHECK_EQ(now(0x3fcef17c), OLDER + 8);
    CHECK_EQ(now(0x3fcef1a4), COEXIST);     /* and those of Wi-Fi and the PHY */
    CHECK_EQ(now(0x3fcef304), COEXIST + 0x160);
    CHECK_EQ(now(0x3fcef308), 0);           /* our_instances_ptr */
    CHECK_EQ(now(0x3fcef3d0), 0);
    CHECK_EQ(now(0x3fcef3d4), PHY);         /* rom_phyFuns */
    CHECK_EQ(now(0x3fcef668), PHY + 0x294);
    CHECK_EQ(now(0x3fcef81c), 0);           /* phy_param_rom */
    CHECK_EQ(now(0x3fcef954), 0);
    /* Next to them: the UART's, the flash's and newlib's, and USB's. */
    CHECK_EQ(now(0x3fcef170), OTHERS);
    CHECK_EQ(now(0x3fcef66c), OTHERS);
    CHECK_EQ(now(0x3fcef818), OTHERS);
    CHECK_EQ(now(0x3fcef758), OTHERS);      /* s_ticks_per_us: who starts a driver sets it */
    CHECK_EQ(now(0x3fceffac), OTHERS);
    unsigned touched = 0;
    for (unsigned i = 0; i < 1024; ++i)
        touched += ram[i] != OTHERS;
    CHECK_EQ(4 * touched, 12 + 36 + 356 + 204 + 664 + 316 + 188 + 1432);
    TEST_END();
}
