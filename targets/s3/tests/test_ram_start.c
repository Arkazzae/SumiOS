/* The start's cache change and clearing (ram_start.c) with a ROM and cache
 * registers of this test's, the record it leaves when the sizes do not take,
 * the copy into SRAM0 with a memory of this test's,
 * the data ranges (ram_data.h) and the flash transfers that use them. The
 * cache itself needs a device: the emulator keeps only bit 0 of the two
 * registers and so cannot tell the sizes apart. */
#include "test.h"
#include "../crash.h"
#include "../flash.h"
#include "../guard.h"
#include "../ram_data.h"
#include "../ram_start.h"
#include "../update/ota.h"
#include "../update/official.h"
#include <setjmp.h>
#include <string.h>

enum { DCTRL = 0x600c4000, ICTRL = 0x600c4060, UART_STATUS = 0x6000001c };
static uint32_t dctrl, ictrl, dctrl_after, ictrl_after;
static char did[256], said[64];
static jmp_buf reset;
static unsigned stopped_why;

static void did_add(const char *what)
{
    size_t n = strlen(did);
    snprintf(did + n, sizeof did - n, "%s ", what);
}

/* SRAM0: one word of it may have a bit that does not hold. */
static uint32_t *weak;
static uint32_t weak_bit;
static void sram0_put(uint32_t *to, uint32_t word)
{
    *to = to == weak ? word & ~weak_bit : word;
}
#define SRAM0_PUT(to, word) sram0_put(to, word)
#define SRAM0_GET(from) (*(from))

static uint32_t reg(uint32_t at)
{
    CHECK(at == DCTRL || at == ICTRL || at == UART_STATUS);
    return at == DCTRL ? dctrl : at == ICTRL ? ictrl : 0;
}
#define REG(a) reg(a)
#define BARRIER() did_add("barrier")

uint32_t disable_i(void);
uint32_t disable_d(void);
void enable_i(uint32_t autoload);
void enable_d(uint32_t autoload);
void config_i(uint32_t size, uint8_t ways, uint8_t line);
void config_d(uint32_t size, uint8_t ways, uint8_t line);
uint32_t disable_i(void)
{
    did_add("off-i");
    return 0;
}
uint32_t disable_d(void)
{
    did_add("off-d");
    return 0;
}
void enable_i(uint32_t autoload)
{
    (void)autoload;
}
void enable_d(uint32_t autoload)
{
    char text[24];
    snprintf(text, sizeof text, "on-d(%u)", (unsigned)autoload);
    did_add(text);
}
static void config(char cache, uint32_t size, unsigned ways, unsigned line)
{
    char text[40];
    snprintf(text, sizeof text, "config-%c(%u,%u,%u)", cache, (unsigned)size, ways, line);
    did_add(text);
}
void config_i(uint32_t size, uint8_t ways, uint8_t line)
{
    config('i', size, ways, line);
    ictrl = ictrl_after;
}
void config_d(uint32_t size, uint8_t ways, uint8_t line)
{
    config('d', size, ways, line);
    dctrl = dctrl_after;
}

static void emit(const char *text)
{
    strncat(said, text, sizeof said - strlen(said) - 1);
}

static ota_running_t running;
#define OTA_RUNNING (&running)

/* guard.c's, whose chip part is not built here. */
void s3_fault_stop(unsigned why)
{
    stopped_why = why;
    s3_fault_record(S3_CRASH_STOP, 0, 0, why, 0);
    longjmp(reset, 1);
}

#include "../ram_start.c"

/* flash.c with a ROM that only counts. */
static unsigned transfers;
int rom_read(uint32_t address, uint32_t *data, int32_t size);
int rom_write(uint32_t address, const uint32_t *data, int32_t size);
int rom_erase_sector(uint32_t sector);
int rom_read(uint32_t address, uint32_t *data, int32_t size)
{
    (void)address, (void)data, (void)size;
    ++transfers;
    return 0;
}
int rom_write(uint32_t address, const uint32_t *data, int32_t size)
{
    (void)address, (void)data, (void)size;
    ++transfers;
    return 0;
}
int rom_erase_sector(uint32_t sector)
{
    (void)sector;
    return 0;
}
#include "../flash.c"

/* The product's table, as ram_table.c makes it. */
#define s3_ram_buffers product_buffers
extern s3_ram_buffer_t product_buffers[];
#include "../ram_table.c"
#undef s3_ram_buffers

enum { ARENA = 64, ROWS = 4 };
static uint32_t arena[ARENA];
s3_ram_buffer_t s3_ram_buffers[ROWS];

static void fill(void)
{
    memset(arena, 0xa5, sizeof arena);
    s3_ram_buffers[0] = (s3_ram_buffer_t){(uintptr_t)&arena[1], 3 * 4};
    s3_ram_buffers[1] = (s3_ram_buffer_t){(uintptr_t)&arena[8], 4};
    s3_ram_buffers[2] = (s3_ram_buffer_t){(uintptr_t)&arena[16], 40 * 4};
    s3_ram_buffers[3] = (s3_ram_buffer_t){0, 0};
}

static bool cleared(unsigned i)
{
    return (i >= 1 && i < 4) || i == 8 || (i >= 16 && i < 56);
}

/* A start with the registers reading this once both sizes are set. */
static bool starts(uint32_t d, uint32_t i)
{
    /* Before that they read as the larger sizes, so an early look fails. */
    dctrl = ictrl = 5;
    dctrl_after = d;
    ictrl_after = i;
    did[0] = said[0] = 0;
    stopped_why = 0;
    fill();
    if (setjmp(reset))
        return false;
    s3_ram_start();
    return true;
}

static void start(void)
{
    memset(&s3_kept, 0, sizeof s3_kept);
    CHECK(starts(1, 1));
    CHECK(!strcmp(did, "off-i off-d config-i(16384,8,32) config-d(32768,8,32) on-d(0) barrier "));
    CHECK(!said[0]);
    for (unsigned i = 0; i < ARENA; ++i)
        CHECK_EQ(arena[i], cleared(i) ? 0 : 0xa5a5a5a5u);
    CHECK_EQ(s3_kept.crash.magic, 0);
    /* Other bits of the registers do not matter. */
    CHECK(starts(0xfffffffb, 0x2b));

    static const uint32_t bad[][2] = {{5, 1}, {0, 1}, {4, 1}, {1, 5}, {1, 0}, {1, 4}, {5, 5}, {0, 0}};
    for (unsigned n = 0; n < sizeof bad / sizeof *bad; ++n) {
        CHECK(!starts(bad[n][0], bad[n][1]));
        CHECK_EQ(stopped_why, 2);
        CHECK(!strcmp(said, "!cache-mode\n"));
        for (unsigned i = 0; i < ARENA; ++i)
            CHECK_EQ(arena[i], 0xa5a5a5a5u);
    }
}

enum { OLD = 0x11111111, NEW = 0x22222222 };

/* What the next start of this build reads after a stop. */
static void recorded(const char *version)
{
    s3_crash_t c;
    s3_crash_boot(3, NEW, running.version);
    CHECK(s3_crash_take(&c));
    CHECK_EQ(c.kind, S3_CRASH_STOP);
    CHECK_EQ(c.cause, 2);
    CHECK_EQ(c.build, NEW);
    CHECK_EQ(c.seconds, 0);
    CHECK_EQ(c.task, 0);
    CHECK(!c.app[0] && !c.app_version[0]);
    CHECK(!strcmp(c.version, version));
}

static void record(void)
{
    memset(&running, 0, sizeof running);
    running.resident.digest[0] = NEW;
    strcpy(running.version, "0.1.0-alpha.7");

    /* The run before, of another build, an hour long and in an app. */
    memset(&s3_kept, 0, sizeof s3_kept);
    char old[32] = "0.1.0-alpha.6";
    s3_crash_boot(1, OLD, old);
    s3_crash_app("snake", "1.2.0");
    s3_kept.run.ms = 3600000;
    s3_kept.run.task = 3;
    CHECK(!starts(5, 1));
    recorded("0.1.0-alpha.7");

    /* A warm restart of the same build, with its own run still there. */
    s3_crash_app("fishing", "1.1.0");
    s3_kept.run.ms = 90000;
    CHECK(!starts(1, 5));
    recorded("0.1.0-alpha.7");

    /* Power up: RTC memory holds anything. */
    memset(&s3_kept, 0xa5, sizeof s3_kept);
    CHECK(!starts(5, 5));
    recorded("0.1.0-alpha.7");

    /* A version that fills its field still ends. */
    memset(running.version, 'x', sizeof running.version);
    memset(&s3_kept, 0xa5, sizeof s3_kept);
    CHECK(!starts(5, 1));
    recorded("xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
}

/* The copy into SRAM0: every word, none beyond, and a stop at the first word
 * that does not hold. */
static void sram0(void)
{
    enum { WORDS = 8 };
    static uint32_t from[WORDS], to[WORDS + 1];
    for (unsigned i = 0; i < WORDS; ++i)
        from[i] = 0x80000001u * (i + 1);
    for (unsigned words = 0; words <= WORDS; words += WORDS) {
        memset(to, 0x5a, sizeof to);
        sram0_copy(to, from, words);
        for (unsigned i = 0; i < WORDS + 1; ++i)
            CHECK_EQ(to[i], i < words ? from[i] : 0x5a5a5a5au);
    }
    for (volatile unsigned at = 0; at < WORDS; ++at) {
        weak = &to[at];
        weak_bit = from[at] & -from[at];
        memset(to, 0x5a, sizeof to);
        said[0] = 0;
        stopped_why = 0;
        if (!setjmp(reset)) {
            sram0_copy(to, from, WORDS);
            CHECK(!"a word that did not hold went unnoticed");
        }
        CHECK_EQ(stopped_why, 2);
        CHECK(!strcmp(said, "!sram0\n"));
        /* Nothing is written after it. */
        if (at + 1 < WORDS)
            CHECK_EQ(to[at + 1], 0x5a5a5a5au);
    }
    weak = NULL;
}

/* The chip's data RAM, spelled out: two holes and the resident code cut it. */
static const struct { uintptr_t start, end; } data[] = {
    {0x3fc88600, 0x3fc90000}, {0x3fc92000, 0x3fce9700}, {0x3fce9c00, 0x3fceee34}, {0x3fcf0000, 0x3fcf8000},
};

static void ranges(void)
{
    for (unsigned i = 0; i < sizeof data / sizeof *data; ++i) {
        uintptr_t a = data[i].start, b = data[i].end;
        CHECK(s3_ram_data(a, 4));
        CHECK(s3_ram_data(b - 4, 4));
        CHECK(s3_ram_data(a, b - a));
        CHECK(!s3_ram_data(a - 4, 4));
        CHECK(!s3_ram_data(a - 4, 8));
        CHECK(!s3_ram_data(b, 4));
        CHECK(!s3_ram_data(b - 4, 8));
        CHECK(!s3_ram_data(a, b - a + 1));
        CHECK(!s3_ram_data(a, 0));
        CHECK(!s3_ram_data(b - 4, 0));
        CHECK(!s3_ram_data(a, SIZE_MAX));
        CHECK(!s3_ram_data(a + 4, (size_t)-4));
    }
    /* Across two ranges, over what lies between. */
    CHECK(!s3_ram_data(0x3fc8fffc, 0x10008));
    CHECK(!s3_ram_data(0x3fce96fc, 0x508));
    CHECK(!s3_ram_data(0x3fceee30, 0x11d4));
    static const uintptr_t outside[] = {
        0, 0x3fc84000, /* sram0 as data */
        0x40374000,    /* and as code */
        0x3fc88000, 0x3fc885fc, /* World1 */
        0x3fc90000, 0x40380000, /* resident code, both buses */
        0x3fce9700, 0x3fce9bfc, /* ABI word and tables */
        0x3fceee34, 0x3c000000, 0x50000000, UINTPTR_MAX - 3,
    };
    for (unsigned i = 0; i < sizeof outside / sizeof *outside; ++i)
        CHECK(!s3_ram_data(outside[i], 4));
    CHECK(!s3_ram_data(UINTPTR_MAX - 3, 8));

    /* The flash transfers take the same memory, in whole words. */
    static const struct { uintptr_t at; bool may; } places[] = {
        {0x3fc88600, true}, {0x3fc885fc, false}, {0x3fc92000, true}, {0x3fc91ffc, false},
        {0x3fce6ffc, true}, {0x3fce7000, true}, {0x3fce96fc, true}, {0x3fce9700, false},
        {0x3fce9c00, true}, {0x3fcf7ffc, true}, {0x3fcf8000, false}, {0x3fc90000, false},
        {0x40374000, false}, {0x3fca0002, false},
    };
    for (unsigned i = 0; i < sizeof places / sizeof *places; ++i) {
        unsigned before = transfers;
        CHECK_EQ(s3_flash_read(0, (void *)places[i].at, 4), places[i].may);
        CHECK_EQ(s3_flash_program(S3_SECTOR, (const void *)places[i].at, 4), places[i].may);
        CHECK_EQ(s3_official_io.read(OFFICIAL_AREA, (void *)places[i].at, 4), places[i].may);
        CHECK_EQ(transfers - before, places[i].may ? 3 : 0);
    }
    CHECK(!s3_flash_read(0, (void *)0x3fc92000, 0));
    CHECK(!s3_flash_read(0, (void *)0x3fc92000, 6));
}

/* The table that the product clears. */
static void table(void)
{
    bool page = false, pixels = false;
    for (const s3_ram_buffer_t *b = product_buffers; b->bytes; ++b) {
        CHECK(s3_ram_data(b->at, b->bytes));
        CHECK(!(b->at & 3) && !(b->bytes & 3));
        page |= b->at <= 0x3fcc9800 && b->at + b->bytes >= 0x3fcc9800 + 65536;
        pixels |= b->at <= 0x3fcd9800 && b->at + b->bytes >= 0x3fcd9800 + 65280;
        for (const s3_ram_buffer_t *a = product_buffers; a < b; ++a)
            CHECK(a->at + a->bytes <= b->at || b->at + b->bytes <= a->at);
    }
    CHECK(page && pixels);
}

int main(void)
{
    start();
    record();
    sram0();
    ranges();
    table();
    TEST_END();
}
