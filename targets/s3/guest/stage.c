/* Starts the guest: what ESP-IDF's second stage does between its checks and
 * the application's first instruction (bootloader_utility.c, load_image to
 * set_cache_and_start_app, v4.4.7 to v6.1.1), for an image that was checked
 * when it was installed.
 *
 * The image's own headers are read and checked again, as flash may have
 * changed. Any doubt ends in a restart into the system, which finds the
 * reason in the word that start.h describes. */
#include "record.h"
#include "start.h"
#include "../boot/loader/trial.h"
#include "../clock.h"
#include <string.h>

#define REG(a) (*(volatile uint32_t *)(a))

extern int rom_read(uint32_t offset, uint32_t *buffer, int32_t bytes);
extern uint32_t disable_i(void), disable_d(void);
extern void enable_i(uint32_t autoload), enable_d(uint32_t autoload);
extern void config_i(uint32_t size, uint8_t ways, uint8_t line);
extern void config_d(uint32_t size, uint8_t ways, uint8_t line);

static void say(const char *text)
{
    while (*text) {
        for (unsigned tries = 100000; (REG(0x6000001c) >> 16 & 1023) >= 64;)
            if (!--tries)
                return;
        REG(0x60000000) = (uint8_t)*text++;
    }
}

static __attribute__((noreturn)) void back(guest_back_t why)
{
    say("!guest\n");
    for (unsigned tries = 100000; (REG(0x6000001c) >> 16 & 1023) && --tries;) {}
    GUEST_STORE = guest_word_make(GUEST_BACK, 0, why);
    *S3_STOPS = s3_stops_word(S3_WANTED);
    REG(0x60008000) |= 1u << 31;
    for (;;) {}
}

static void read(uint32_t at, void *to, uint32_t bytes)
{
    if (rom_read(at, to, (int32_t)bytes))
        back(GUEST_BACK_FLASH);
}

/* Code memory takes whole words only. Each is read back. */
static void load(uint32_t at, uint32_t to, uint32_t bytes)
{
    uint32_t part[256];
    for (uint32_t done = 0; done < bytes;) {
        uint32_t n = bytes - done < sizeof part ? bytes - done : sizeof part;
        read(at + done, part, n);
        for (uint32_t i = 0; i < n / 4; ++i) {
            REG(to + done + i * 4) = part[i];
            if (REG(to + done + i * 4) != part[i])
                back(GUEST_BACK_FLASH);
        }
        done += n;
    }
}

static void map(uint32_t entry, uint32_t from, uint32_t pages)
{
    for (uint32_t i = 0; i < pages; ++i)
        REG(0x600c5000 + (entry + i) * 4) = from / GUEST_PAGE + i;
}

uint32_t stage(void)
{
    /* The sizes that ESP-IDF's second stage runs with, and off: from here to
     * the end nothing reads flash but the ROM. */
    disable_i();
    disable_d();
    config_i(0x4000, 8, 32);
    config_d(0x8000, 8, 32);
    disable_i();
    disable_d();
    /* It hands over at 80 MHz from the PLL, and leaves the crystal's rate
     * for the application. */
    s3_clock_switch(0);
    REG(0x600080c0) = 40 | 40 << 16;

    guest_record_t record;
    guest_image_t image;
    union { uint32_t word[GUEST_HEAD / 4]; uint8_t byte[GUEST_HEAD]; } head;
    uint32_t ended;
    read(GUEST_RECORD, &record, sizeof record);
    read(GUEST_ENDED, &ended, sizeof ended);
    if (!guest_record_sound(&record) || ended != UINT32_MAX)
        back(GUEST_BACK_RECORD);
    read(record.at, &head, GUEST_HEAD);
    if (guest_image_head(&image, head.byte, record.size) != GUEST_OK)
        back(GUEST_BACK_RECORD);
    while (image.count < image.total) {
        read(record.at + image.at, &head, GUEST_SEGMENT_HEAD);
        if (guest_image_segment(&image, head.byte) != GUEST_OK)
            back(GUEST_BACK_RECORD);
    }
    if (guest_image_end(&image) != GUEST_OK || image.size != record.size)
        back(GUEST_BACK_RECORD);
    uint32_t digest[GUEST_DIGEST / 4];
    read(record.at + record.size - GUEST_DIGEST, digest, GUEST_DIGEST);
    if (memcmp(digest, record.digest, GUEST_DIGEST))
        back(GUEST_BACK_RECORD);

    /* After deep sleep an application finds its RTC memory as it left it. */
    bool slept = (REG(0x60008038) & 63) == 5;
    for (unsigned i = 0; i < 512; ++i)
        REG(0x600c5000 + i * 4) = 1u << 14;
    for (unsigned i = 0; i < image.count; ++i) {
        const guest_segment_t *s = &image.segment[i];
        uint32_t from = record.at + s->from, page = (s->to & 0x1ffffff) / GUEST_PAGE;
        uint32_t pages = (s->to % GUEST_PAGE + s->bytes + GUEST_PAGE - 1) / GUEST_PAGE;
        if (s->kind == GUEST_TO_RAM || (s->kind == GUEST_TO_RTC && !slept))
            load(from, s->to, s->bytes);
        if (s->kind == GUEST_MAP_CONSTANTS || s->kind == GUEST_MAP_TEXT)
            map(page, from, pages);
        if (s->kind == GUEST_MAP_CONSTANTS)
            map(511, from, 1);
    }

    /* The bus to the flash as that stage leaves it (bootloader_init_spi_flash):
     * lines driven high in the dummy cycles, one cycle around chip select. */
    REG(0x60003008) |= 1u << 3 | 1u << 18 | 1u << 19;
    REG(0x60002008) |= 1u << 3 | 1u << 18 | 1u << 19;
    REG(0x60003010) &= ~0x3ffu;
    REG(0x60003018) |= 1u << 6 | 1u << 7;

    say("S3:guest\n");
    REG(0x600c4004) &= ~3u; /* Both windows, for both cores. */
    REG(0x600c4064) &= ~3u;
    enable_i(0);
    enable_d(0);
    /* Again: with ESP-IDF's stage they are clear after this, whatever the ROM does to them. */
    REG(0x600c4004) &= ~3u;
    REG(0x600c4064) &= ~3u;
    __asm__ volatile ("memw; isync" ::: "memory");
    return image.entry;
}
