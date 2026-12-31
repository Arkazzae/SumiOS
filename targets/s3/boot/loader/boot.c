/* ESP32-S3. ROM has already set up SPI flash, UART0 and CPU0. */
#include "image.h"
#include "screen.h"
#include "pick.h"
#include "trial.h"
#ifdef S3_AB_BOOT
#include "slots.h"
#include <string.h>
#endif

/* The host test includes this file and brings these instead. */
#ifdef __XTENSA__
#include "pins.h"
#include "../../vendor/on.h"
#undef S3_VENDOR_ON
#define S3_VENDOR_ON 0          /* Whatever the system has: CPU1 is in reset here. */
#include "../mapper.h"
#define REG(addr) (*(volatile uint32_t *)(addr))
#define STAGE ((uint32_t *)RAM_DATA)
#define CODE ((uint32_t *)RAM_CODE)

static const uint8_t *map(uint32_t offset, uint32_t size)
{
    map_flash_pages(MAPPED_PAGE, offset, (size + 65535) / 65536);
    return (const uint8_t *)MAPPED_BASE;
}
#endif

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

#ifdef S3_AB_BOOT
static bool read_meta(uint32_t at, void *out, unsigned n)
{
    return rom_read(at, out, n) == 0;
}

static bool consume_trial(uint32_t at, const void *src, unsigned n)
{
    extern int rom_write(uint32_t, const uint32_t *, int32_t);
    if (n != 4 || (at != OTA_META_A + OTA_TRIED && at != OTA_META_B + OTA_TRIED))
        return false;
    return rom_write(at, src, n) == 0;
}
#endif

uint32_t boot(void)
{
    /* The ROM leaves the crystal divided by 2. At 40 MHz instead of 20 all
     * the hashing below takes half the time. The PLL is the system's work. */
    REG(0x600c0060) &= ~0x3ffu;
    /* End ROM flash-boot protection only. Leave unrelated watchdog bits alone. */
    REG(0x600080b0) = 0x50d83aa1;
    REG(0x60008098) &= ~(1u << 12);
    REG(0x600080b0) = 0;
    REG(0x6001f064) = 0x50d83aa1;
    REG(0x6001f048) &= ~(1u << 14);
    REG(0x6001f064) = 0;
    /* The super watchdog counts from a reset of the RTC part, power-on
     * included, and resets the chip after 3 s. The ROM leaves it so. From here
     * the chip feeds it by itself; MWDT0 watches the system. TRM, ch. 13. */
    REG(0x600080b8) = 0x8f1d312a;
    REG(0x600080b4) |= 1u << 31;
    REG(0x600080b8) = 0;

    marker("S3:loader\n");
#ifdef S3_BOOT_SCREEN
    loader_screen_begin(STAGE);
#endif
    /* Update the ROM's RAM descriptor for the 8 MiB chip. Its
     * initial read limit may exclude RESCUE even with an 8 MiB image header. */
    if (!rom_flash || rom_config(rom_flash[0], 8u << 20, 65536, 4096, 256, 0xffff)) {
        marker("!flash-config\n");
        return 0;
    }
    uint32_t cause = REG(0x60008038) & 63;
#ifdef S3_BOOT_PICKER
    extern uint8_t menu_begin[], menu_end[];
    memset(menu_begin, 0, (uintptr_t)menu_end - (uintptr_t)menu_begin);
    loader_menu_init(cause);
#endif
    bool often = s3_stopped_often(S3_STOPS, cause);
    if (often)
        marker("S3:stopped three times\n");
#ifdef S3_AB_BOOT
    const ota_io_t io = {.read = read_meta, .program = consume_trial};
    OTA_RUNNING->state = OTA_FACTORY;
    OTA_RUNNING->slot = OTA_A;
    OTA_RUNNING->resident = primary_image;
    memcpy(OTA_RUNNING->version, ota_identity, 32);
    memcpy(OTA_RUNNING->apps, ota_identity + 32, 32);
    if (!often && s3_load_slot(OTA_RUNNING, &io, rom_read, map, STAGE, CODE, S3_TRIAL, cause)) {
#ifdef S3_BOOT_SCREEN
        loader_screen_finish();
#endif
        marker(OTA_RUNNING->slot == OTA_A ? "S3:slot-a\n" : "S3:slot-b\n");
        s3_begin_boot(&OTA_RUNNING->resident, OTA_RUNNING->slot);
        marker("S3:primary\n");
        return ENTRY;
    }
#endif
#ifdef S3_BOOT_PICKER
    loader_trial = false; /* A failed signed slot can fall back to factory A. */
#endif
    bool failed = !often && S3_TRIAL->slot == PRIMARY && s3_unconfirmed(S3_TRIAL, cause, &primary_image);
    if (failed)
        marker("S3:unconfirmed\n");
    uint32_t slot = choose_image(often || failed ? NULL : &primary_image, &rescue_image, rom_read,
                                 map, STAGE, CODE);
    if (slot == PRIMARY) {
#ifdef S3_BOOT_SCREEN
        loader_screen_finish();
#endif
        s3_begin_boot(&primary_image, PRIMARY);
    }
    marker(slot == PRIMARY ? "S3:primary\n" : slot == RESCUE ? "S3:rescue\n" : "S3:halt\n");
    return slot ? ENTRY : 0;
}
