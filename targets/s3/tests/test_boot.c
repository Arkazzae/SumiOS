/* The whole second stage on the host, start after start: the real boot()
 * with this file's flash, registers and RTC memory. Built twice, for the
 * factory system alone and with signed A/B slots (S3_AB_BOOT, two files as
 * arguments). */
#include "../boot/loader/image.h"
#include "test.h"
#include <string.h>

typedef struct {
    uint32_t offset, value;
    const image_t *pin;
    uint8_t trailer[33];
} bad_t;
#include "loader_vectors.h"
#define primary_image primary
#define rescue_image rescue

static uint8_t flash[8 << 20];
/* The code's data alias and the staging area above it: data may move down. */
static uint32_t ram[(SEGMENT_LIMIT + IMAGE_LIMIT) / 4];
#define STAGE (ram + SEGMENT_LIMIT / 4)
#define CODE ram

/* A character leaves the UART when the next one is written. */
static uint32_t fifo, why_reset, sysclk, other;
static uint32_t super, super_key;        /* the super watchdog */
static char said[256];
static void flush(void)
{
    size_t n = strlen(said);
    if (fifo && n + 1 < sizeof said) {
        said[n] = (char)fifo;
        said[n + 1] = 0;
    }
    fifo = 0;
}
static uint32_t *reg(uint32_t addr)
{
    if (addr == 0x60000000)
        flush();
    else
        other = 0;
    if (addr == 0x600080b4)
        CHECK_EQ(super_key, 0x8f1d312a);    /* or the write is lost */
    return addr == 0x600080b4 ? &super : addr == 0x600080b8 ? &super_key : addr == 0x60000000 ? &fifo : addr == 0x60008038 ? &why_reset :
           addr == 0x600c0060 ? &sysclk : &other;
}
#define REG(addr) (*reg(addr))

static uint32_t timer[32], trial[10];
#define S3_TG0(offset) timer[(offset) / 4]
#define S3_TRIAL ((volatile s3_trial_t *)trial)
#include "../boot/loader/trial.h"
_Static_assert(sizeof trial == sizeof(s3_trial_t), "trial record");
volatile uint32_t s3_stops;

static const uint8_t *map(uint32_t offset, uint32_t size)
{
    CHECK(offset + size <= sizeof flash);
    return flash + offset;
}

#ifdef S3_AB_BOOT
#include "../update/ota.h"
#include "../guest/move.h"
static ota_running_t running;
static uint8_t ota_identity[64] = "1.2.3-beta.8";
#define OTA_RUNNING (&running)
int rom_write(uint32_t offset, const uint32_t *buffer, int32_t bytes);
int rom_write(uint32_t offset, const uint32_t *buffer, int32_t bytes)
{
    memcpy(flash + offset, buffer, (size_t)bytes);
    return 0;
}
#endif

uint32_t boot(void);
#include "../boot/loader/boot.c"

static const uint32_t descriptor[1];
const uint32_t *rom_flash = descriptor;
int rom_config(uint32_t id, uint32_t size, uint32_t block, uint32_t sector, uint32_t page,
               uint32_t mask)
{
    (void)id, (void)block, (void)sector, (void)page, (void)mask;
    CHECK_EQ(sysclk & 0x3ff, 0);        /* 40 MHz before the first use of the flash */
    return size != sizeof flash;
}
int rom_read(uint32_t offset, uint32_t *buffer, int32_t bytes)
{
    CHECK(offset + (uint32_t)bytes <= sizeof flash);
    memcpy(buffer, flash + offset, (size_t)bytes);
    return 0;
}

enum { POWER = 1, SOFTWARE = 3, WATCHDOG = 7, USB_UART = 21, USB_JTAG = 22 };
#define TIMES "S3:stopped three times\n"
#define LOST "S3:unconfirmed\n"

/* One start with this cause. What the loader says after its first line. */
static const char *start(uint32_t why)
{
    why_reset = why;
    /* A reset of the CPU alone leaves the PLL as the source. */
    uint32_t clock = why == SOFTWARE ? 0xa8401 : 0xa8001;
    sysclk = clock;
    super = 0x04b00000;                     /* as a reset of the RTC part leaves it */
    said[0] = 0;
    memset(CODE, 0, SEGMENT_LIMIT);
    bool entered = boot();
    flush();
    CHECK(!strncmp(said, "S3:loader\n", 10));
    CHECK_EQ(sysclk, clock & ~0x3ffu);
    CHECK_EQ(entered, !strstr(said, "S3:halt"));
    CHECK_EQ(super, 0x84b00000);            /* fed by the chip, or it resets after 3 s */
    CHECK_EQ(super_key, 0);
    if (strstr(said, "S3:rescue"))
        CHECK(!memcmp(CODE, rescue_bytes + 56, 1024));
    return said + 10;
}
#define SAYS(why, text) CHECK(!strcmp(start(why), text))

/* What the system does: the first frame, a minute, a restart it wants. */
static void confirm(void)
{
    s3_confirm_boot();
    CHECK(!S3_TRIAL->pending && !(timer[0x48 / 4] >> 31));
}
static void minute(void)
{
    s3_stops = s3_stops_word(0);
}
static void wanted(void)
{
    s3_stops = s3_stops_word(S3_WANTED);
}

/* A confirmed system that then stops, `times` in a row, from a count of 0. */
static void stops(unsigned times, const char *system)
{
    for (unsigned i = 0; i < times; ++i) {
        confirm();
        SAYS(i % 2 ? WATCHDOG : SOFTWARE, system);
    }
}

static void loop(const char *system)
{
    /* Power on with rubbish in RTC memory. */
    s3_stops = 0xa5a5a5a5;
    memset(trial, 0xa5, sizeof trial);
    SAYS(POWER, system);
    stops(2, system);
    confirm();
    SAYS(SOFTWARE, TIMES "S3:rescue\n");
    CHECK_EQ(s3_stops, s3_stops_word(S3_STOPS_MOST)); /* For the rescue. */
    /* Leaving the rescue, by any way, tries the system again, three times. */
    static const uint32_t ways[] = {POWER, USB_UART, USB_JTAG};
    for (unsigned i = 0; i < 3; ++i) {
        SAYS(ways[i], system);
        stops(2, system);
        confirm();
        SAYS(WATCHDOG, TIMES "S3:rescue\n");
    }
    SAYS(WATCHDOG, system); /* The rescue itself stopped. */
    CHECK_EQ(s3_stops, s3_stops_word(1));

    /* A minute between two stops, however many. */
    for (unsigned i = 0; i < 10; ++i) {
        minute();
        stops(2, system);
    }
    /* A restart that the system wants is none, and the two before it are
     * forgotten. */
    for (unsigned i = 0; i < 10; ++i) {
        wanted();
        confirm();
        SAYS(SOFTWARE, system);
        CHECK_EQ(s3_stops, s3_stops_word(0));
    }
    stops(2, system);
    wanted();
    confirm();
    SAYS(SOFTWARE, system);
    stops(2, system);
    confirm();
    SAYS(SOFTWARE, TIMES "S3:rescue\n");

    /* Every cause that the chip can give, three and more times. */
    for (uint32_t why = 0; why < 64; ++why) {
        bool counts = why == 3 || (why >= 7 && why <= 9) || why == 11 || why == 12 || why == 13 ||
                      why == 17;
        minute();
        for (unsigned i = 1; i <= 7; ++i) {
            confirm();
            SAYS(why, counts && i % 3 == 0 ? TIMES "S3:rescue\n" : system);
        }
        /* One that does not count ends the row. */
        minute();
        stops(2, system);
        confirm();
        SAYS(why, counts ? TIMES "S3:rescue\n" : system);
    }

    /* One wrong bit in the word, and any other number, is a count of 0. */
    for (unsigned n = 0; n < 256; ++n)
        for (unsigned bit = 0; bit < 33; ++bit) {
            s3_stops = s3_stops_word(n);
            if (bit < 32)
                s3_stops ^= 1u << bit;
            bool good = bit == 32;
            CHECK_EQ(s3_stopped_often(&s3_stops, SOFTWARE), good && n == 2);
            CHECK_EQ(s3_stops, s3_stops_word(good && n < 3 ? n + 1 : good && n == S3_WANTED ? 0 : 1));
        }
    /* The rescue is damaged too. Power still gives the system a chance. */
    minute();
    flash[RESCUE + 64] ^= 1;
    stops(2, system);
    confirm();
    SAYS(SOFTWARE, TIMES "S3:halt\n");
    SAYS(POWER, system);
    flash[RESCUE + 64] ^= 1;
}

/* ram_start.c stops a start whose cache sizes did not take: before the first
 * frame, so it is not confirmed, and with the cause of a fault. The factory
 * system has no other to fall back to than the rescue. */
static void cache_stop_alone(void)
{
    SAYS(POWER, "S3:primary\n");
    SAYS(SOFTWARE, LOST "S3:rescue\n");
}

/* The factory system alone. */
static void single(void)
{
    memset(flash, 255, sizeof flash);
    memcpy(flash + PRIMARY, primary_bytes, sizeof primary_bytes);
    memcpy(flash + RESCUE, rescue_bytes, sizeof rescue_bytes);
    loop("S3:primary\n");
    /* A failed trial goes its own way and counts. */
    SAYS(POWER, "S3:primary\n");
    SAYS(WATCHDOG, LOST "S3:rescue\n");
    CHECK_EQ(s3_stops, s3_stops_word(1));
    SAYS(SOFTWARE, LOST "S3:rescue\n");
    SAYS(SOFTWARE, TIMES "S3:rescue\n");
    cache_stop_alone();
    /* The user or the host may stop it before it is confirmed. */
    for (unsigned i = 0; i < 5; ++i)
        SAYS(i % 2 ? USB_UART : POWER, "S3:primary\n");
    /* A damaged system needs no count. */
    flash[PRIMARY + 64] ^= 1;
    SAYS(POWER, "S3:rescue\n");
}

#ifdef S3_AB_BOOT
static void install(const char *path, uint32_t slot, bool stable)
{
    uint8_t *meta = flash + ota_meta(slot);
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (!f)
        return;
    CHECK_EQ(fread(meta, 1, OTA_PAGE, f), OTA_PAGE);
    CHECK(fread(flash + slot, 1, OTA_LIMIT, f) > IMAGE_LIMIT);
    fclose(f);
    memcpy(ota_identity + 32, ((const ota_header_t *)meta)->apps, 32);
    if (stable) {
        const uint32_t mark = OTA_MARK;
        memcpy(meta + OTA_TRIED, &mark, 4);
        memcpy(meta + OTA_ACCEPTED, &mark, 4);
    }
}

#define SLOT_A "S3:slot-a\nS3:primary\n"
#define SLOT_B "S3:slot-b\nS3:primary\n"
static void slots(char **files)
{
    /* An update on trial that never confirms: back to the factory system,
     * and the stop counts. */
    single();
    memcpy(flash + PRIMARY, primary_bytes, sizeof primary_bytes);
    install(files[0], OTA_B, false);
    SAYS(POWER, SLOT_B);
    SAYS(WATCHDOG, "S3:primary\n");
    CHECK_EQ(s3_stops, s3_stops_word(1));
    confirm();
    SAYS(SOFTWARE, "S3:primary\n");
    confirm();
    SAYS(SOFTWARE, TIMES "S3:rescue\n");

    /* The rescue does not use up a trial. */
    SAYS(POWER, "S3:primary\n");
    stops(2, "S3:primary\n");
    install(files[0], OTA_B, false);
    memset(flash + OTA_META_B + OTA_PAGE, 255, OTA_SECTOR - OTA_PAGE);
    SAYS(SOFTWARE, TIMES "S3:rescue\n");
    SAYS(POWER, SLOT_B);

    /* Two accepted systems. */
    install(files[0], OTA_B, true);
    install(files[1], OTA_A, true);
    loop(SLOT_A);
    /* Neither gets as far as its first frame: A, B, A, then the rescue. */
    for (unsigned i = 0; i < 3; ++i) {
        SAYS(i ? USB_UART : POWER, SLOT_A);
        SAYS(WATCHDOG, SLOT_B);
        SAYS(SOFTWARE, SLOT_A);
        SAYS(WATCHDOG, TIMES "S3:rescue\n");
    }
    /* An accepted system whose caches do not take (ram_start.c): three such
     * starts in a row, a fault's restart each, reach the rescue. */
    minute();
    SAYS(POWER, SLOT_A);
    SAYS(SOFTWARE, SLOT_B);
    SAYS(SOFTWARE, SLOT_A);
    SAYS(SOFTWARE, TIMES "S3:rescue\n");
    /* An update that does so goes back to the other slot at once. */
    install(files[0], OTA_B, true);
    install(files[1], OTA_A, false);
    memset(flash + OTA_META_A + OTA_PAGE, 255, OTA_SECTOR - OTA_PAGE);
    minute();
    SAYS(POWER, SLOT_A);
    SAYS(SOFTWARE, SLOT_B);
    CHECK_EQ(s3_stops, s3_stops_word(1));
    confirm();
    SAYS(POWER, SLOT_B);
    install(files[0], OTA_B, true);
    install(files[1], OTA_A, true);

    /* A starts and stops later, B is not touched. */
    minute();
    stops(2, SLOT_A);
    /* Both damaged, and the factory system overwritten. */
    flash[OTA_A + 64] ^= 1;
    SAYS(POWER, SLOT_B);
    flash[OTA_B + 64] ^= 1;
    SAYS(POWER, "S3:rescue\n");
}

/* A guest needs system B's place, so a running B is copied to A
 * (../guest/move.c). A cut at any change leaves B to start. */
static unsigned change, cut_at, partial;
static bool power = true;
static bool move_read(uint32_t at, void *to, unsigned n)
{
    memcpy(to, flash + at, n);
    return power;
}
static unsigned moved(unsigned n)
{
    if (!power)
        return 0;
    if (++change != cut_at)
        return n;
    power = false;
    return partial == 0 ? 0 : partial == 1 ? n / 2 : n;
}
static bool in_a(uint32_t at, unsigned n)
{
    return (at >= OTA_META_A && at + n <= OTA_META_B) || (at >= OTA_A && at + n <= OTA_A + OTA_LIMIT);
}
static bool move_program(uint32_t at, const void *from, unsigned n)
{
    CHECK(in_a(at, n) && n <= OTA_PAGE - at % OTA_PAGE);
    const uint8_t *p = from;
    for (unsigned i = 0, end = moved(n); i < end; ++i)
        flash[at + i] &= p[i];
    return power;
}
static bool move_erase(uint32_t at)
{
    CHECK(in_a(at, OTA_SECTOR) && !(at % OTA_SECTOR));
    memset(flash + at, 255, moved(OTA_SECTOR));
    return power;
}

static int move_all(void)
{
    static const ota_io_t io = {move_read, move_program, move_erase};
    guest_move_t m;
    if (!guest_move_begin(&m, &running, &io))
        return -2;
    int more;
    while ((more = guest_move_step(&m)) > 0) {}
    CHECK_EQ(guest_move_step(&m), -1); /* It is over, either way. */
    return more;
}

static void to_a(const char *file)
{
    static uint8_t before[sizeof flash];
    memset(flash, 255, sizeof flash);
    memcpy(flash + PRIMARY, primary_bytes, sizeof primary_bytes);
    memcpy(flash + RESCUE, rescue_bytes, sizeof rescue_bytes);
    install(file, OTA_B, false);
    minute();
    SAYS(POWER, SLOT_B);
    CHECK_EQ(move_all(), -2); /* On trial itself. */
    install(file, OTA_B, true);
    confirm();
    SAYS(POWER, SLOT_B);
    memcpy(before, flash, sizeof flash);
    change = 0;
    CHECK_EQ(move_all(), 0);
    unsigned all = change;
    /* A is on trial. When it fails, B is still there. */
    CHECK(!memcmp(flash + OTA_A, flash + OTA_B, ((const ota_header_t *)(flash + OTA_META_A))->size));
    CHECK(!memcmp(flash + OTA_META_A, flash + OTA_META_B, OTA_PAGE));
    SAYS(POWER, SLOT_A);
    CHECK_EQ(running.state, OTA_TRIAL);
    CHECK_EQ(move_all(), -2);
    SAYS(WATCHDOG, SLOT_B);
    /* And when it does not, A stays, also without B. */
    memcpy(flash, before, sizeof flash);
    minute();
    CHECK_EQ(running.slot, OTA_B);
    CHECK_EQ(move_all(), 0);
    SAYS(POWER, SLOT_A);
    const uint32_t mark = OTA_MARK;
    memcpy(flash + OTA_META_A + OTA_ACCEPTED, &mark, 4);
    confirm();
    memset(flash + OTA_META_B, 255, OTA_SECTOR);
    memset(flash + OTA_B, 0x5a, OTA_LIMIT);
    SAYS(POWER, SLOT_A);
    CHECK_EQ(running.state, OTA_STABLE);
    CHECK_EQ(move_all(), -2); /* Nothing to move. */
    /* Another header than the one that started. */
    memcpy(flash, before, sizeof flash);
    minute();
    SAYS(POWER, SLOT_B);
    flash[OTA_META_B + offsetof(ota_header_t, resident) + 8] ^= 1;
    CHECK_EQ(move_all(), -2);
    /* B changed under it: no A comes of it. */
    memcpy(flash, before, sizeof flash);
    flash[OTA_B + ((const ota_header_t *)(flash + OTA_META_B))->size - 1] ^= 1;
    CHECK_EQ(move_all(), -1);
    CHECK_EQ(flash[OTA_META_A], 255);
    for (partial = 0; partial < 3; ++partial)
        for (unsigned at = 1; at <= all; at += at < 40 || all - at < 40 ? 1 : 211) {
            memcpy(flash, before, sizeof flash);
            power = true;
            change = 0;
            cut_at = at;
            CHECK(move_all() < 0);
            power = true;
            minute();
            SAYS(POWER, at == all && partial == 2 ? SLOT_A : SLOT_B);
        }
    cut_at = 0;
}
#endif

int main(int argc, char **argv)
{
    (void)errors, (void)mapped, (void)mapped_bytes;
#ifdef S3_AB_BOOT
    if (argc != 3)
        return 2;
    slots(argv + 1);
    to_a(argv[1]);
#else
    (void)argv;
    CHECK_EQ(argc, 1);
    single();
#endif
    TEST_END();
}
