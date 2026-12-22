/* Host NOR model for native A/B boot and two-pass installation. */
#include "../boot/loader/slots.h"
#include "test.h"
#include <string.h>

enum { LIMIT = IMAGE_LIMIT + 8192 };
static uint8_t flash[8 << 20], first[LIMIT], second[LIMIT];
/* The code's data alias and the staging area above it: data may move down.
 * The second update keeps its data low (tests/device/update/ota_vectors.py). */
enum { LOW_DATA = 0x3fc96000 };
static uint32_t ram[(SEGMENT_LIMIT + IMAGE_LIMIT) / 4];
static ota_running_t factory = {.state = OTA_FACTORY, .slot = OTA_A, .version = "1.2.3-beta.8"};
static ota_header_t header[2];
static unsigned size, changes, fail_change, fail_read, corrupt, mapped;
static s3_trial_t trial;

static bool read_at(uint32_t at, void *out, unsigned n)
{
    if (!n || at >= sizeof flash || n > sizeof flash - at || ((at | n | (uintptr_t)out) & 3))
        abort();
    if (at == fail_read)
        return false;
    memcpy(out, flash + at, n);
    return true;
}

static int read_image(uint32_t at, uint32_t *out, int32_t n)
{
    return !read_at(at, out, (unsigned)n);
}

static const uint8_t *map(uint32_t offset, uint32_t n)
{
    CHECK(offset == OTA_A + IMAGE_LIMIT || offset == OTA_B + IMAGE_LIMIT);
    CHECK_EQ(n, 4144);
    mapped = offset - IMAGE_LIMIT;
    return flash + offset;
}

static bool area(uint32_t at)
{
    return (at >= OTA_A && at < OTA_A + OTA_LIMIT) || (at >= OTA_B && at < OTA_B + OTA_LIMIT);
}

static bool program(uint32_t at, const void *input, unsigned n)
{
    if (!n || n > OTA_PAGE || at % OTA_PAGE || ((uintptr_t)input | n) % 4)
        abort();
    if (area(at)) {
        uint32_t meta = ota_meta(at >= OTA_B ? OTA_B : OTA_A);
        /* A cut here, even on the last page, can never publish this image. */
        CHECK_EQ(flash[meta], 255);
    } else {
        unsigned page = at % OTA_SECTOR;
        CHECK(at - page == OTA_META_A || at - page == OTA_META_B);
        CHECK((!page && n == OTA_PAGE) || ((page == OTA_TRIED || page == OTA_ACCEPTED) && n == 4));
    }
    const uint8_t *p = input;
    bool ok = ++changes != fail_change;
    for (unsigned i = 0; i < (ok ? n : n / 2); ++i) {
        if ((flash[at + i] & p[i]) != p[i])
            abort();
        flash[at + i] &= p[i];
    }
    if (at == corrupt)
        flash[at] ^= 1;
    return ok;
}

static bool erase(uint32_t at)
{
    CHECK(!(at % OTA_SECTOR));
    CHECK(at == OTA_META_A || at == OTA_META_B || area(at));
    bool ok = ++changes != fail_change;
    memset(flash + at, 255, ok ? OTA_SECTOR : OTA_SECTOR / 2);
    return ok;
}

static const ota_io_t io = {read_at, program, erase};

static void reset(void)
{
    memset(flash, 255, sizeof flash);
    trial = (s3_trial_t){0};
    changes = fail_change = fail_read = corrupt = 0;
}

static ota_running_t select_slot(unsigned cause)
{
    ota_running_t r = factory;
    mapped = 0;
    if (s3_load_slot(&r, &io, read_image, map, ram + SEGMENT_LIMIT / 4, ram,
                     &trial, cause)) {
        CHECK_EQ(r.slot, mapped);
        CHECK_EQ(ram[3], r.slot == OTA_B ? 1 : 2);
        uint32_t at = r.slot == OTA_B ? RAM_DATA : LOW_DATA;
        CHECK(!memcmp(ram + (SEGMENT_LIMIT - (RAM_DATA - at)) / 4, "S3MAP001", 8));
    }
    return r;
}

static bool stream(const ota_running_t *r, const uint8_t *file, unsigned n,
                   const ota_header_t *approved, unsigned chunk)
{
    ota_stream_t s;
    ota_begin(&s, r, approved ? &io : NULL, approved);
    for (unsigned at = 0; at < n; at += chunk) {
        unsigned take = n - at < chunk ? n - at : chunk;
        if (!ota_feed(&s, file + at, take)) {
            CHECK(!ota_finish(&s) && !ota_feed(&s, file, 1));
            return false;
        }
    }
    bool ok = ota_finish(&s);
    CHECK(!ota_finish(&s) && !ota_feed(&s, file, 1));
    return ok;
}

static void syntax(void)
{
    static const char versions[][32] = {"1.2.3-alpha.9", "1.2.3-alpha.10", "1.2.3-beta.1",
                                        "1.2.3-rc.1", "1.2.3", "1.2.10", "1.3.0", "2.0.0"};
    static const char invalid[][32] = {"", "1..2", "1.02.3", "2.0.0-", "2.0.0-rc",
        "2.0.0-rc.1x", "2.0.0\0x", "2.0.0-rc.111111", "2.0.0-aa.1", "111111.0.0",
        "99999.99999.99999-alpha.9999999"};
    for (unsigned i = 0; i < sizeof versions / 32; ++i) {
        for (unsigned j = 0; j < sizeof versions / 32; ++j)
            CHECK_EQ(ota_newer(versions[i], versions[j]), i > j);
        for (unsigned j = 0; j < sizeof invalid / 32; ++j)
            CHECK(!ota_newer(versions[i], invalid[j]) && !ota_newer(invalid[j], versions[i]));
    }
    for (unsigned n = 1; n <= 2048; n *= 7)
        CHECK(stream(&factory, first, size, NULL, n));
    for (unsigned i = 0; i < OTA_PAGE; i += 7) {
        first[i] ^= 1;
        CHECK(!stream(&factory, first, size, &header[0], 517));
        first[i] ^= 1;
    }
    first[size - 1] ^= 1;
    CHECK(!stream(&factory, first, size, NULL, 37));
    first[size - 1] ^= 1;
    CHECK(!stream(&factory, first, size - 1, NULL, 1));
    CHECK(!stream(&factory, first, size + 1, NULL, 512));
    CHECK(!stream(&factory, second, size, &header[0], 512));
    ota_running_t bad = factory;
    bad.apps[0] ^= 1;
    CHECK(!stream(&bad, first, size, &header[0], 512));
    CHECK_EQ(changes, 0);
}

static void interrupted(void)
{
    /* Erase metadata, erase payload sectors, program pages, publish. */
    unsigned total = 2 + (size - OTA_PAGE + OTA_PAGE - 1) / OTA_PAGE +
                     (size - OTA_PAGE + OTA_SECTOR - 1) / OTA_SECTOR;
    const unsigned cuts[] = {1, 2, 3, 4, 18, 19, 20, total / 2, total - 1, total};
    for (unsigned i = 0; i < sizeof cuts / sizeof *cuts; ++i) {
        reset();
        fail_change = cuts[i];
        CHECK(!stream(&factory, first, size, &header[0], 513));
        CHECK_EQ(changes, cuts[i]);
        CHECK_EQ(select_slot(1).state, OTA_FACTORY);
    }
    reset();
    corrupt = OTA_B + 256;
    CHECK(!stream(&factory, first, size, &header[0], 512));
    CHECK_EQ(select_slot(1).state, OTA_FACTORY);
    reset();
    fail_read = OTA_B + IMAGE_LIMIT;
    CHECK(!stream(&factory, first, size, &header[0], 512));
    fail_read = 0;
    CHECK_EQ(select_slot(1).state, OTA_FACTORY);
    reset();
    CHECK(stream(&factory, first, size, &header[0], 257));
    CHECK_EQ(changes, total);
    fail_change = changes + 1;
    CHECK_EQ(select_slot(1).state, OTA_FACTORY); /* Torn trial marker. */
    CHECK_EQ(select_slot(1).state, OTA_FACTORY);
    reset();
    CHECK(stream(&factory, first, size, &header[0], 501));
    ota_running_t r = select_slot(1);
    CHECK_EQ(r.state, OTA_TRIAL);
    fail_change = changes + 1;
    CHECK(!ota_confirm(&io, &r)); /* Torn confirmation. */
    CHECK_EQ(select_slot(1).state, OTA_FACTORY);
}

static void rotate(void)
{
    reset();
    memset(flash + OTA_A, 0x7e, 4096);
    CHECK(stream(&factory, first, size, &header[0], 511));
    unsigned before = changes;
    CHECK(!stream(&factory, second, size, &header[1], 512)); /* Untried update. */
    CHECK_EQ(changes, before);
    CHECK(!memcmp(flash + OTA_B, first + OTA_PAGE, size - OTA_PAGE));
    CHECK(!memcmp(flash + OTA_META_B, first, OTA_PAGE));
    CHECK_EQ(flash[OTA_A], 0x7e);
    ota_running_t b = select_slot(1);
    CHECK_EQ(b.state, OTA_TRIAL);
    CHECK(!stream(&b, second, size, &header[1], 512));
    CHECK_EQ(select_slot(1).state, OTA_FACTORY); /* Power loss after trial start. */
    CHECK(ota_confirm(&io, &b));
    CHECK_EQ(select_slot(1).state, OTA_STABLE);
    CHECK_EQ(select_slot(1).slot, OTA_B);
    CHECK(!stream(&b, first, size, NULL, 512)); /* Replay. */
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(stream(&b, second, size, NULL, 991));
        CHECK(stream(&b, second, size, &header[1], 197));
        CHECK(!memcmp(flash + OTA_B, first + OTA_PAGE, size - OTA_PAGE));
        CHECK(!memcmp(flash + OTA_A, second + OTA_PAGE, size - OTA_PAGE));
        ota_running_t a = select_slot(1);
        CHECK_EQ(a.slot, OTA_A);
        CHECK_EQ(a.state, OTA_TRIAL);
        if (!i) {
            CHECK_EQ(select_slot(1).slot, OTA_B); /* Retry after a failed A. */
            continue;
        }
        CHECK(ota_confirm(&io, &a));
        CHECK_EQ(select_slot(1).slot, OTA_A);
        CHECK(!stream(&a, first, size, NULL, 512)); /* Downgrade. */
        trial.slot = OTA_B;
        s3_mark_trial(&trial, &a.resident);
        CHECK_EQ(select_slot(3).slot, OTA_A);
        trial.slot = OTA_A;
        CHECK_EQ(select_slot(3).slot, OTA_B);
        CHECK_EQ(select_slot(1).slot, OTA_A);
    }
    unsigned damaged[] = {OTA_META_A, OTA_META_A + 128, OTA_META_A + 255, OTA_A, OTA_A + 77,
                          OTA_A + 9000, OTA_A + IMAGE_LIMIT, OTA_A + size - OTA_PAGE - 1};
    for (unsigned i = 0; i < sizeof damaged / sizeof *damaged; ++i) {
        flash[damaged[i]] ^= 1;
        CHECK_EQ(select_slot(1).slot, OTA_B);
        flash[damaged[i]] ^= 1;
    }
    fail_read = OTA_A + 4096;
    CHECK_EQ(select_slot(1).slot, OTA_B);
    CHECK_EQ(flash[RESCUE], 255);
    CHECK_EQ(flash[0x10000], 255);
    CHECK_EQ(flash[0x530000], 255);
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    for (unsigned i = 0; i < 2; ++i) {
        FILE *f = fopen(argv[i + 1], "rb");
        uint8_t *buf = i ? second : first;
        if (!f)
            return 2;
        unsigned n = (unsigned)fread(buf, 1, LIMIT, f);
        if (n <= IMAGE_LIMIT || n >= LIMIT || (i && n != size) || ferror(f))
            return 2;
        fclose(f);
        memcpy(header + i, buf, OTA_PAGE);
        size = n;
    }
    memcpy(factory.apps, header->apps, 32);
    reset();
    syntax();
    interrupted();
    rotate();
    TEST_END();
}
