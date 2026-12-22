/* The blocks that could feel the clock, RAM only. See README.md.
 *
 * Reads the control bus, the card, the flash and the entropy source at
 * 40 MHz, starts the clock as the system does and reads them again. Flash,
 * eFuse and card are only read. */
#include "clock.c"
#include "boot/loader/sha256.h"
#include "bus.h"
#include "card/sd.h"
#include "keys.h"
#include "vault.h"
#include "lines.h"
#include <string.h>

unsigned s3_ticks_us = 40;

#define ROM(type, address) ((type)(uintptr_t)(address))
#define rom_flash_attach ROM(void (*)(uint32_t, int), 0x40000aec)
#define rom_flash_read ROM(int (*)(uint32_t, uint32_t *, int32_t), 0x40000a20)
#define rom_icache_off ROM(uint32_t (*)(void), 0x4000186c)
#define rom_dcache_off ROM(uint32_t (*)(void), 0x40001884)
#define rom_dcache_on ROM(void (*)(uint32_t), 0x40001890)
#define rom_owner_init ROM(void (*)(void), 0x40001974)
#define rom_mmu_init ROM(void (*)(void), 0x40001998)
#define rom_config_dcache ROM(void (*)(uint32_t, uint8_t, uint8_t), 0x40001a28)

enum {
    ROUNDS = 200, SECTORS = 512,
    SLOT = 0x20000, FLASH_BYTES = 256 * 1024, PAGE = 65536, FIRST = 64,
    CACHE_CLOCK = 0x60003014, DIRECT_CLOCK = 0x60002014,
    BY_2 = 1 << 16 | 1,         /* the divider of the product's image header */
    CODEC = 0x18, SENSOR = 0x69,
};

static uint32_t piece[1024];

static void stage(const char *what)
{
    begin("stage", what);
    end();
}

static void result(uint32_t ticks, s3_sha256_t *hash)
{
    uint8_t digest[32];
    uint32_t d[2];
    s3_sha256_end(hash, digest);
    memcpy(d, digest, sizeof d);
    num("us", ticks / 16);
    num("d0", d[0]);
    num("d1", d[1]);
    end();
}

/* Two chips with a known answer, and the keyboard's settings written and
 * read back. */
static void bus(const char *at)
{
    stage("bus");
    uint32_t bad = 0, codec = 0, sensor = 0, ticks = 0;
    bool keys = s3_keys_init();
    for (unsigned i = 0; i < ROUNDS; ++i) {
        uint8_t high = 0, low = 0, id = 0;
        uint32_t from = crystal_ticks();
        bool good = s3_bus_read(CODEC, 0xfd, &high, 1) && s3_bus_read(CODEC, 0xfe, &low, 1) &&
                    s3_bus_read(SENSOR, 0, &id, 1);
        ticks += crystal_ticks() - from;
        uint32_t both = (uint32_t)high << 8 | low;
        if (!i) {
            codec = both;
            sensor = id;
        }
        bad += !good || both != codec || id != sensor;
        s3_ram_progress();
    }
    begin("bus", at);
    num("keys", keys);
    num("bad", bad);
    num("codec", codec);
    num("sensor", sensor);
    num("us", ticks / 16);
    end();
}

static uint32_t since(uint32_t start)
{
    s3_ram_progress();
    return (crystal_ticks() - start) / 16000;
}

/* sd.c as card/blocks.c drives it, with the watchdogs fed: a missing card
 * takes 1.5 seconds. */
static void card(const char *at)
{
    stage("card");
    uint32_t bad = 0, ticks = 0, start = crystal_ticks();
    static sd_t sd;
    enum sd_result answer;
    sd_start(&sd, 0);
    while ((answer = sd_init(&sd, since(start))) == SD_WAIT) {}
    uint64_t sectors = answer == SD_READY ? sd.sectors : 0;
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    for (unsigned i = 0; sectors && i < SECTORS; ++i) {
        uint32_t from = crystal_ticks();
        while ((answer = sd_read(&sd, since(from), i, (uint8_t *)piece)) == SD_WAIT) {}
        bad += answer != SD_READY;
        ticks += crystal_ticks() - from;
        s3_sha256_add(&hash, piece, SD_BYTES);
        s3_ram_progress();
    }
    sd_stop(&sd);
    begin("card", at);
    num("sectors", (uint32_t)sectors);
    num("bad", bad);
    result(ticks, &hash);
}

static void flash_setup(void)
{
    stage("flash");
    rom_flash_attach(0, 0);
    rom_icache_off();
    rom_dcache_off();
    rom_owner_init();
    rom_mmu_init();
    for (unsigned i = 0; i < FLASH_BYTES / PAGE; ++i)
        wr(0x600c5000 + 4 * (FIRST + i), SLOT / PAGE + i);
    wr(0x600c4004, rd(0x600c4004) & ~1u);
    rom_config_dcache(0x8000, 8, 32);
    rom_dcache_on(0);
}

/* The installed system's first 256 KB: more than the cache holds, so each
 * pass reads the chip. */
static void flash(const char *at, bool cache)
{
    const volatile uint32_t *view = (const volatile uint32_t *)(uintptr_t)(0x3c000000u + FIRST * PAGE);
    uint32_t bad = 0, ticks = 0;
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    for (unsigned pos = 0; pos < FLASH_BYTES; pos += sizeof piece) {
        uint32_t from = crystal_ticks();
        if (cache)
            for (unsigned i = 0; i < sizeof piece / 4; ++i)
                piece[i] = view[pos / 4 + i];
        else
            bad += rom_flash_read(SLOT + pos, piece, sizeof piece) != 0;
        ticks += crystal_ticks() - from;
        s3_sha256_add(&hash, piece, sizeof piece);
        s3_ram_progress();
    }
    begin("flash", at);
    num("cache", cache);
    num("clock", rd(cache ? CACHE_CLOCK : DIRECT_CLOCK));
    num("mode", rd((cache ? CACHE_CLOCK : DIRECT_CLOCK) - 12));
    num("bad", bad);
    result(ticks, &hash);
}

/* Only whether it worked: a random number is nobody's business. */
static void entropy(const char *at)
{
    stage("random");
    uint8_t one[32], two[32];
    uint32_t from = crystal_ticks();
    bool good = vault_random(one, sizeof one) && vault_random(two, sizeof two);
    uint32_t ticks = crystal_ticks() - from;
    begin("random", at);
    num("good", good);
    num("differ", memcmp(one, two, sizeof one) != 0);
    num("us", ticks / 16);
    end();
}

static void parts(const char *at)
{
    bus(at);
    card(at);
    stage("flash");
    flash(at, false);
    flash(at, true);
    entropy(at);
}

void probe(void)
{
#ifdef S3_COLD_BOOT
    s3_confirm_boot();
#endif
    usb_send("\n@parts\n");
    begin("chip", 0);
    num("reset", rd(0x60008038) & 63);
    num("mhz", now());
    end();
    flash_setup();
    parts("slow");

    stage("switch");
    unsigned mhz = s3_clock_start();
    s3_ticks_us = mhz;
    begin("switch", 0);
    num("mhz", mhz);
    num("sysclk", rd(SYSCLK));
    num("period", rd(CPU_PERIOD));
    end();
    if (mhz == 240) {
        parts("fast");
        /* The wire as fast as the product has it, half of 80 MHz. */
        stage("flash");
        wr(CACHE_CLOCK, BY_2);
        wr(DIRECT_CLOCK, BY_2);
        flash("wire", false);
        flash("wire", true);
    }
    used = 0;
    add("@done");
    num("lines", lines);
    end();
    /* It ends at full speed: the reset that follows starts from the PLL. */
    for (;;)
        s3_ram_progress();
}
