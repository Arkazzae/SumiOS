/* App launch checks over a flash image in memory: packages of one to four
 * pages, a changed byte on each page, pins that do not match the mapping,
 * bounds at the partition's end and relaunches. Then the other tables that an
 * app names itself, at every address. The window copies pages
 * where the board writes MMU entries, and poisons the entries it unmaps. */
#include "test.h"
#include "../boot/catalog/map.h"
#include "../boot/loader/sha256.h"
#include "system/catalog.h"
#include <string.h>

enum { PAGE = OS_APP_PAGE, WINDOW = CATALOG_PAGES_MAX, INVALID = 1u << 14, POISON = 0xee };

static uint8_t flash[S3_END - S3_APPS];
static _Alignas(4) uint8_t mapped[WINDOW * PAGE];
static uint32_t entries[WINDOW];
static unsigned calls, widest;

static const uint8_t *window(uint32_t offset, unsigned pages)
{
    ++calls;
    if (pages > widest)
        widest = pages;
    for (unsigned i = 0; i < WINDOW; ++i) {
        if (i < pages) {
            CHECK(offset >= S3_APPS && offset + (i + 1) * PAGE <= S3_END);
            memcpy(mapped + i * PAGE, flash + (offset - S3_APPS + i * PAGE), PAGE);
            entries[i] = offset / PAGE + i;
        } else {
            memset(mapped + i * PAGE, POISON, PAGE);
            entries[i] = INVALID;
        }
    }
    return mapped;
}

static bool unmapped(void)
{
    for (unsigned i = 0; i < WINDOW; ++i)
        if (entries[i] != INVALID)
            return false;
    return true;
}

typedef struct {
    uint32_t size, code, app; /* Bytes, offset of the code, offset of the descriptor. */
    uint32_t calls[4];        /* open, close, key and draw. */
    uint16_t needs;
} shape_t;

static shape_t shape(uint32_t size)
{
    uint32_t code = (size - 256) & ~3u;
    uint32_t base = OS_APP_CODE + code;
    return (shape_t){size, code, (sizeof(os_package_t) + 3) & ~3u,
                     {base, base + 16, base + 32, size - 4 + OS_APP_CODE}, 3};
}

/* The pin of `size` bytes, its digest in big-endian words as bind.py writes. */
static image_t pin_of(const uint8_t *raw, uint32_t size)
{
    image_t pin = {size, {0}};
    s3_sha256_t hash;
    uint8_t digest[32];
    s3_sha256_begin(&hash);
    s3_sha256_add(&hash, raw, size);
    s3_sha256_end(&hash, digest);
    for (unsigned i = 0; i < 8; ++i)
        pin.digest[i] = (uint32_t)digest[i * 4] << 24 | (uint32_t)digest[i * 4 + 1] << 16 |
                        (uint32_t)digest[i * 4 + 2] << 8 | digest[i * 4 + 3];
    return pin;
}

/* Writes a package at `at` and returns its pin. */
static image_t put(uint32_t at, const shape_t *s)
{
    uint8_t *raw = flash + (at - S3_APPS);
    CHECK(at >= S3_APPS && at % PAGE == 0 && s->size <= S3_END - at);
    for (uint32_t i = 0; i < s->size; ++i)
        raw[i] = (uint8_t)(i * 7 + i / PAGE * 13 + 1);
    os_package_t h = {
        .magic = OS_PACKAGE_MAGIC, .format = OS_PACKAGE_FORMAT, .header = sizeof h,
        .size = s->size, .api = SUMIOS_API, .needs = s->needs, .app = OS_APP_DATA + s->app,
        .code = s->code, .code_end = s->size, .id = "wide", .name = "Wide", .version = "1.0.0",
    };
    memcpy(raw, &h, sizeof h);
    uint32_t words[6] = {SUMIOS_API, 16, s->calls[0], s->calls[1], s->calls[2], s->calls[3]};
    memcpy(raw + s->app, words, sizeof words);
    uint32_t crc = catalog_crc(0, raw + 16, s->size - 16);
    memcpy(raw + offsetof(os_package_t, crc), &crc, 4);
    CHECK(!catalog_check((const os_package_t *)raw, s->size, s->size));

    return pin_of(raw, s->size);
}

static uint32_t pages_of(uint32_t size)
{
    return (size + PAGE - 1) / PAGE;
}

/* Maps a package and checks that every page reads as in flash, the last
 * byte included, and that the rest of the window is unmapped. */
static bool maps(const image_t *pin, uint32_t at)
{
    const os_app_t *app = s3_map_package(pin, at, 200, window);
    uint32_t pages = pages_of(pin->size);
    if (!app || (const uint8_t *)app != mapped + (((const os_package_t *)mapped)->app - OS_APP_DATA) ||
        memcmp(mapped, flash + (at - S3_APPS), pin->size))
        return false;
    for (unsigned i = 0; i < WINDOW; ++i)
        if (entries[i] != (i < pages ? at / PAGE + i : INVALID) ||
            (i >= pages && mapped[i * PAGE] != POISON))
            return false;
    return mapped[pin->size - 1] == flash[at - S3_APPS + pin->size - 1];
}

static void sizes(void)
{
    static const uint32_t list[] = {2000, PAGE, PAGE + 4, 2 * PAGE + 300, 3 * PAGE + 100,
                                    4 * PAGE - 4, 4 * PAGE};
    for (unsigned n = 0; n < sizeof list / sizeof *list; ++n) {
        memset(flash, 0xff, sizeof flash);
        shape_t s = shape(list[n]);
        const uint32_t at = S3_APPS + PAGE;
        image_t pin = put(at, &s);
        CHECK(maps(&pin, at));

        /* One changed byte on any page, with the catalog CRC repaired, and
         * the last byte of the package. */
        uint32_t pages = pages_of(s.size);
        for (uint32_t page = 0; page <= pages; ++page) {
            uint32_t where = page < pages ? page * PAGE + (page == pages - 1 ? (s.size - page * PAGE) / 2 : PAGE / 2)
                                          : s.size - 1;
            if (where < s.app + 24)
                where = s.app + 24; /* Past the descriptor on a short first page. */
            uint8_t *byte = flash + (at - S3_APPS + where);
            *byte ^= 0x10;
            uint32_t crc = catalog_crc(0, flash + (at - S3_APPS + 16), s.size - 16);
            memcpy(flash + (at - S3_APPS + offsetof(os_package_t, crc)), &crc, 4);
            CHECK(!s3_map_package(&pin, at, 200, window) && unmapped());
            *byte ^= 0x10;
        }
        put(at, &s);
        CHECK(maps(&pin, at));

        /* A pin for only the first pages of the same package. */
        if (pages > 1) {
            image_t short_pin = pin_of(flash + (at - S3_APPS), (pages - 1) * PAGE);
            CHECK(!s3_map_package(&short_pin, at, 200, window) && unmapped());
        }

        /* The last pages of the partition, and one page further. */
        const uint32_t last = S3_END - pages * PAGE;
        put(last, &s);
        CHECK(maps(&pin, last));
        calls = widest = 0;
        CHECK(!s3_map_package(&pin, last + PAGE, 200, window) && unmapped());
        CHECK(!s3_map_package(&pin, S3_END, 200, window) && unmapped());
        CHECK(!s3_map_package(&pin, at + 4096, 200, window) && unmapped());
        CHECK(!s3_map_package(&pin, S3_APPS - PAGE, 200, window) && unmapped());
        CHECK(!s3_map_package(&pin, 0, 200, window) && unmapped());
        CHECK(!s3_map_package(&pin, UINT32_MAX & ~(PAGE - 1u), 200, window) && unmapped());
        CHECK_EQ(widest, 0);
        CHECK_EQ(calls, 6);
        CHECK(!s3_map_package(&pin, at, s.needs - 1, window) && unmapped());
        CHECK(maps(&pin, at));
    }
}

static void bounds(void)
{
    memset(flash, 0xff, sizeof flash);
    /* Larger than the window: refused before anything is mapped. */
    image_t huge = {4 * PAGE + 4, {0}};
    calls = widest = 0;
    CHECK(!s3_map_package(&huge, S3_APPS, 200, window) && unmapped() && widest == 0);
    image_t empty = {0, {0}};
    CHECK(!s3_map_package(&empty, S3_APPS, 200, window) && unmapped() && widest == 0);

    /* Callbacks just outside the code, and a descriptor with another API. */
    for (unsigned k = 0; k < 4; ++k) {
        for (int side = 0; side < 2; ++side) {
            shape_t s = shape(3 * PAGE + 100);
            s.calls[k] = side ? OS_APP_CODE + s.size : OS_APP_CODE + s.code - 4;
            image_t pin = put(S3_APPS, &s);
            CHECK(!s3_map_package(&pin, S3_APPS, 200, window) && unmapped());
        }
    }
    shape_t s = shape(2 * PAGE);
    image_t pin = put(S3_APPS, &s);
    uint32_t api = SUMIOS_API + 1;
    memcpy(flash + s.app, &api, 4);
    pin = pin_of(flash, s.size);
    CHECK(!s3_map_package(&pin, S3_APPS, 200, window) && unmapped());
}

/* A four-page app, a one-page app and the four-page one again: nothing of
 * the longer mapping survives the shorter one. */
static void relaunch(void)
{
    memset(flash, 0xff, sizeof flash);
    shape_t wide = shape(4 * PAGE - 8), small = shape(3000);
    image_t a = put(S3_APPS, &wide), b = put(S3_APPS + 4 * PAGE, &small);
    for (unsigned i = 0; i < 20; ++i) {
        CHECK(maps(&a, S3_APPS));
        CHECK(maps(&b, S3_APPS + 4 * PAGE));
        CHECK(entries[1] == INVALID && entries[3] == INVALID && mapped[3 * PAGE] == POISON);
    }
    CHECK(maps(&a, S3_APPS));
}

/* A second table that an app names with os_become. Only the places where one
 * lies pass, whatever else the bytes there and around them look like. */
static void tables(void)
{
    enum { TABLE = 24 };
    shape_t s = shape(PAGE + 3000);
    const uint32_t words[6] = {SUMIOS_API, 16, s.calls[0], s.calls[1], s.calls[2], s.calls[3]};
    const uint32_t good[] = {s.app, s.app + TABLE + 8, PAGE - 12, s.code - TABLE};
    memset(flash, 0xff, sizeof flash);
    put(S3_APPS, &s);
    uint8_t *raw = flash;
    for (unsigned i = 0; i < sizeof good / sizeof *good; ++i)
        memcpy(raw + good[i], words, sizeof words);
    uint32_t crc = catalog_crc(0, raw + 16, s.size - 16);
    memcpy(raw + offsetof(os_package_t, crc), &crc, 4);
    image_t pin = pin_of(raw, s.size);
    CHECK(s3_map_package(&pin, S3_APPS, 200, window));

    /* Every address of the window, and some before and behind it. */
    unsigned found = 0;
    for (uint32_t at = 0; at < WINDOW * PAGE; ++at) {
        bool is = false;
        for (unsigned i = 0; i < sizeof good / sizeof *good; ++i)
            is |= at == good[i];
        found += is;
        if (s3_map_table(mapped, OS_APP_DATA + at) != is)
            CHECK_EQ(at, UINT32_MAX);
    }
    CHECK_EQ(found, sizeof good / sizeof *good);
    static const uint32_t outside[] = {0, 1, 4, OS_APP_DATA - 4, OS_APP_DATA - TABLE, OS_APP_DATA + WINDOW * PAGE,
                                       OS_APP_CODE, 0x3fcb0000, 0x40380000, 0x60000000, UINT32_MAX, UINT32_MAX - 3,
                                       OS_APP_DATA + 0x80000000u};
    for (unsigned i = 0; i < sizeof outside / sizeof *outside; ++i)
        CHECK(!s3_map_table(mapped, outside[i]));
    CHECK(!s3_map_table(mapped, OS_APP_CODE + good[1]));

    /* A whole table in the code, across its start, and in the header. */
    for (uint32_t at = s.code - TABLE + 4; at <= s.code + 8; at += 4) {
        memcpy(mapped + at, words, sizeof words);
        CHECK(!s3_map_table(mapped, OS_APP_DATA + at));
    }
    memcpy(mapped + s.code - TABLE, words, sizeof words);
    CHECK(s3_map_table(mapped, OS_APP_DATA + s.code - TABLE));
    const uint32_t header = ((const os_package_t *)mapped)->header;
    memcpy(mapped + header - 4, words, sizeof words);
    CHECK(!s3_map_table(mapped, OS_APP_DATA + header - 4));

    /* Each word that the system goes by, one step outside. */
    uint8_t *table = mapped + good[1];
    const uint32_t first = OS_APP_CODE + s.code, end = OS_APP_CODE + s.size;
    for (unsigned k = 0; k < 6; ++k) {
        const uint32_t bad[] = {k ? first - 4 : SUMIOS_API + 1, k ? end : 0, k ? 0 : UINT32_MAX};
        for (unsigned i = 0; i < 3; ++i) {
            memcpy(table + k * 4, &bad[i], 4);
            /* How much memory it wants is for the app host to judge. */
            CHECK_EQ(s3_map_table(mapped, OS_APP_DATA + good[1]), k == 1);
        }
        memcpy(table + k * 4, &words[k], 4);
        CHECK(s3_map_table(mapped, OS_APP_DATA + good[1]));
    }
}

int main(void)
{
    sizes();
    bounds();
    relaunch();
    tables();
    if (!test_failures)
        printf("Mapped packages of 1 to 4 pages; refused changed pages, short pins and bounds\n"
               "Found the other tables of a package at their own addresses only\n");
    TEST_END();
}
