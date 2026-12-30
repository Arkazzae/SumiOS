#pragma once
/* Images of another firmware made here, and flash with a power cut at any
 * change. For test_guest.c and test_guest_page.c. */
#include "../guest/install.h"
#include "test.h"
#include <string.h>

/* --- Images --- */

static uint8_t file[8 << 20];
static uint32_t size;

static inline void word(uint32_t at, uint32_t v)
{
    for (unsigned i = 0; i < 4; ++i)
        file[at + i] = (uint8_t)(v >> 8 * i);
}

typedef struct {
    uint32_t to, bytes;
} seg_t;

enum { CODE = 0x40375400 };
static const seg_t usual[] = {
    {0x3c010020, 0x40}, {0x3fc91000, 0x204}, {0x40374000, 0x2000}, {0x42000020, 0x124}, {0x600fe000, 0x10},
};
#define COUNT(a) (sizeof(a) / sizeof *(a))

/* The sums at the end of the image whose segments end at `end`. */
static inline uint32_t seal(uint32_t at, uint32_t end, uint8_t sum)
{
    uint32_t body = at + ((end - at) | 15) + 1;
    memset(file + end, 0, body - end);
    file[body - 1] = sum ^ 0xef;
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    s3_sha256_add(&hash, file + at, body - at);
    s3_sha256_end(&hash, file + body);
    return body + 32;
}

/* An image at `at`, laid out as esptool does: a mapped segment begins where
 * its address has the same place in a page. Returns its end. */
static inline uint32_t image(uint32_t at, const seg_t *s, unsigned n, uint32_t entry)
{
    uint8_t sum = 0;
    uint32_t p = at + 24;
    memset(file + at, 0, 24);
    file[at] = 0xe9;
    file[at + 2] = 2;
    file[at + 3] = 0x3f;
    word(at + 4, entry);
    file[at + 8] = 0xee;
    file[at + 12] = 9;
    word(at + 17, 0xffff);
    file[at + 23] = 1;
    unsigned total = 0;
    for (unsigned i = 0; i < n; ++i) {
        uint32_t to = s[i].to;
        if ((to >> 24) == 0x3c || (to >> 24) == 0x42) {
            uint32_t gap = (to - (p - at + 8)) % 65536;
            if (gap) {
                gap = (gap - 8) % 65536;
                word(p, 0);
                word(p + 4, gap);
                memset(file + p + 8, 0, gap);
                p += 8 + gap;
                ++total;
            }
        }
        word(p, to);
        word(p + 4, s[i].bytes);
        p += 8;
        for (uint32_t k = 0; k < s[i].bytes; ++k, ++p)
            sum ^= file[p] = (uint8_t)(k * 7 + i * 31 + (k >> 8));
        ++total;
    }
    file[at + 1] = (uint8_t)total;
    return seal(at, p, sum);
}

static inline void alone(void)
{
    size = image(0, usual, COUNT(usual), CODE);
}

/* Sums made right again after a change at the start of an application alone,
 * so that nothing but the change can be what is refused. */
static inline void reseal(void)
{
    uint32_t p = 24;
    uint8_t sum = 0;
    for (unsigned i = 0; i < file[1]; ++i) {
        uint32_t n = guest_word(file + p + 4);
        if (n > size || p + 8 + n > size)
            return;
        p += 8;
        while (n--)
            sum ^= file[p++];
    }
    size = seal(0, p, sum);
}

typedef struct {
    uint8_t type, subtype;
    uint32_t at, bytes;
    const char *name;
    uint32_t flags;
} row_t;

static inline void rows(const row_t *r, unsigned n, bool md5)
{
    memset(file + 0x8000, 0xff, 0xc00);
    for (unsigned i = 0; i < n; ++i) {
        uint8_t *e = file + 0x8000 + i * 32;
        e[0] = 0xaa, e[1] = 0x50, e[2] = r[i].type, e[3] = r[i].subtype;
        word(0x8004 + i * 32, r[i].at);
        word(0x8008 + i * 32, r[i].bytes);
        memset(e + 12, 0, 16);
        memcpy(e + 12, r[i].name, strlen(r[i].name));
        word(0x801c + i * 32, r[i].flags);
    }
    if (!md5)
        return;
    uint8_t *e = file + 0x8000 + n * 32;
    svc_md5_t m;
    svc_md5_begin(&m);
    svc_md5_add(&m, file + 0x8000, n * 32);
    e[0] = e[1] = 0xeb;
    svc_md5_end(&m, e + 16);
}

static const row_t table[] = {
    {1, 2, 0x9000, 0x5000, "nvs", 0},          {1, 0, 0xe000, 0x2000, "otadata", 0},
    {0, 0x10, 0x10000, 0x20000, "app0", 0},    {0, 0x11, 0x30000, 0x20000, "app1", 0},
    {1, 0x82, 0x50000, 0x3a0000, "spiffs", 0}, {1, 0x81, 0x3f0000, 0x3000, "small", 2},
    {1, 3, 0x3f3000, 0x10000, "coredump", 0},
};

/* A second stage where those of ESP-IDF 5 lie, a table and an application.
 * The file ends at `end`. */
static inline void merged(const row_t *r, unsigned n, uint32_t app, uint32_t end)
{
    static const seg_t stage[] = {{0x3fce2820, 0x100}, {0x403c8700, 0x80}, {0x403cb700, 0x200}};
    memset(file, 0xff, sizeof file);
    image(0, stage, COUNT(stage), 0x403c8704);
    rows(r, n, true);
    uint32_t stop = image(app, usual, COUNT(usual), CODE);
    size = end ? end : stop;
}

/* --- Flash with a power cut --- */

static uint8_t flash[8 << 20], first[8 << 20];
static unsigned change, cut_at, partial; /* The change that is cut, and where. */
static bool power;
static bool slot_a; /* The system moves there, and nothing else is written. */

static inline bool ok(uint32_t at, unsigned n, bool writing)
{
    bool in = at < sizeof flash && n <= sizeof flash - at && !(at % 4) && !(n % 4);
    if (writing && slot_a)
        in = in && ((at >= OTA_META_A && at + n <= OTA_META_B) || (at >= OTA_A && at + n <= OTA_A + OTA_LIMIT));
    else if (writing)
        in = in && ((at >= 0x8000 && at + n <= 0x9000) || (at >= 0xa000 && at + n <= 0xb000) ||
                    (at >= 0xf000 && at + n <= 0x10000) || (at >= GUEST_AT && at + n <= GUEST_END));
    CHECK(in);
    return in && power;
}

static inline bool flash_read(uint32_t at, void *to, unsigned n)
{
    if (!ok(at, n, false) || n > 256)
        return false;
    memcpy(to, flash + at, n);
    return true;
}

static inline unsigned done(unsigned n)
{
    if (++change != cut_at)
        return n;
    power = false;
    return partial == 0 ? 0 : partial == 1 ? n / 2 : n;
}

static inline bool flash_program(uint32_t at, const void *from, unsigned n)
{
    /* The board writes from RAM only, and a constant lies in flash. Here one
     * cannot be written, so this stops at it. */
    *(volatile uint8_t *)(uintptr_t)from = *(const uint8_t *)from;
    CHECK(n <= 256 - at % 256);
    if (!ok(at, n, true))
        return false;
    const uint8_t *p = from;
    for (unsigned i = 0; i < n; ++i)
        CHECK_EQ(flash[at + i] & p[i], p[i]); /* It was erased. */
    for (unsigned i = 0, end = done(n); i < end; ++i)
        flash[at + i] &= p[i];
    return power;
}

static inline bool flash_erase(uint32_t at)
{
    CHECK_EQ(at % 4096, 0);
    if (!ok(at, 4096, true))
        return false;
    memset(flash + at, 0xff, done(4096));
    return power;
}

static const ota_io_t io = {flash_read, flash_program, flash_erase};

/* SumiOS in flash, and rubbish where a guest will be. */
static inline void sumios(void)
{
    for (uint32_t i = 0; i < sizeof flash; i += 4) {
        uint32_t v = i * 2654435761u;
        memcpy(flash + i, &v, 4);
    }
    memset(flash + 0xf000, 0xff, 4096);
    memcpy(first, flash, sizeof first);
    power = true;
    change = cut_at = 0;
}

/* What no guest may change, whatever happens. */
static inline void untouched(void)
{
    CHECK(!memcmp(flash, first, 0x8000));
    CHECK(!memcmp(flash + 0x9000, first + 0x9000, 0x1000));
    CHECK(!memcmp(flash + 0xb000, first + 0xb000, 0x4000));
    CHECK(!memcmp(flash + 0x10000, first + 0x10000, GUEST_AT - 0x10000));
    CHECK(!memcmp(flash + GUEST_END, first + GUEST_END, sizeof flash - GUEST_END));
}
