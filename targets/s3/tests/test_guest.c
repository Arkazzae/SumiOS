/* Another firmware: the reader of its file, the plan of its place in flash,
 * the write with a power cut at every change, the way back, and the decision
 * at the start. The images are made here. */
#include "../guest/install.h"
#include "../guest/start.h"
#include "test.h"
#include <stdlib.h>
#include <string.h>

/* --- Images --- */

static uint8_t file[8 << 20];
static uint32_t size;

static void word(uint32_t at, uint32_t v)
{
    for (unsigned i = 0; i < 4; ++i)
        file[at + i] = (uint8_t)(v >> 8 * i);
}

typedef struct {
    uint32_t to, bytes;
} seg_t;

enum { START = 0x40375400 };
static const seg_t usual[] = {
    {0x3c010020, 0x40}, {0x3fc91000, 0x204}, {0x40374000, 0x2000}, {0x42000020, 0x124}, {0x600fe000, 0x10},
};
#define COUNT(a) (sizeof(a) / sizeof *(a))

/* The sums at the end of the image whose segments end at `end`. */
static uint32_t seal(uint32_t at, uint32_t end, uint8_t sum)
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
static uint32_t image(uint32_t at, const seg_t *s, unsigned n, uint32_t entry)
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

static void alone(void)
{
    size = image(0, usual, COUNT(usual), START);
}

/* Sums made right again after a change at the start of an application alone,
 * so that nothing but the change can be what is refused. */
static void reseal(void)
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

static void rows(const row_t *r, unsigned n, bool md5)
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
static void merged(const row_t *r, unsigned n, uint32_t app, uint32_t end)
{
    static const seg_t stage[] = {{0x3fce2820, 0x100}, {0x403c8700, 0x80}, {0x403cb700, 0x200}};
    memset(file, 0xff, sizeof file);
    image(0, stage, COUNT(stage), 0x403c8704);
    rows(r, n, true);
    uint32_t stop = image(app, usual, COUNT(usual), START);
    size = end ? end : stop;
}

static guest_file_t f;

static guest_error_t scan(uint32_t piece)
{
    guest_file_begin(&f, size);
    for (uint32_t at = 0; at < size;) {
        uint32_t n = piece ? piece : 1 + (uint32_t)rand() % 700;
        n = n < size - at ? n : size - at;
        /* Only what is in the file may be read. */
        uint8_t *part = malloc(n);
        memcpy(part, file + at, n);
        bool more = guest_file_feed(&f, part, n);
        free(part);
        if (!more)
            break;
        at += n;
    }
    return guest_file_end(&f);
}

static void good_files(void)
{
    static const uint32_t pieces[] = {1, 3, 32, 4096, 65536, 0, 0};
    for (unsigned i = 0; i < COUNT(pieces); ++i) {
        alone();
        CHECK_EQ(scan(pieces[i]), GUEST_OK);
        CHECK_EQ(f.app, 0);
        CHECK_EQ(f.image.size, size);
        CHECK_EQ(f.image.entry, START);
        CHECK(!memcmp(f.digest, file + size - 32, 32));
        CHECK_EQ(f.parts, 2);
        CHECK_EQ(f.part[0].subtype, 2);
        CHECK_EQ(f.part[1].subtype, 0x82);

        merged(table, COUNT(table), 0x10000, 0);
        CHECK_EQ(scan(pieces[i]), GUEST_OK);
        CHECK_EQ(f.app, 0x10000);
        CHECK(!strcmp(f.app_name, "app0"));
        CHECK_EQ(f.image.size, size - 0x10000);
        CHECK_EQ(f.parts, 3); /* No otadata, no coredump. */
        for (unsigned k = 0; k < 3; ++k)
            CHECK_EQ(f.part[k].held, 0);
    }
    /* A file as long as the flash, erased behind the application. */
    merged(table, COUNT(table), 0x10000, sizeof file);
    CHECK_EQ(scan(65536), GUEST_OK);
    CHECK_EQ(f.part[1].held, 0);
    /* One with settings and files of its own. The last one is cut off. */
    file[0x9100] = 0;
    file[0x3f0000 - 1] = 7;
    size = 0x3f0800;
    file[size - 1] = 0;
    CHECK_EQ(scan(4096), GUEST_OK);
    CHECK_EQ(f.part[0].held, 0x5000);
    CHECK_EQ(f.part[1].held, 0x3a0000);
    CHECK_EQ(f.part[2].held, 0x800);
    CHECK_EQ(f.part[0].sum, guest_crc(0, file + 0x9000, 0x5000));

    /* Which application: factory, the first ota, then test, if it is there. */
    row_t r[] = {{0, 0x20, 0x90000, 0x20000, "t", 0}, {0, 0x11, 0x70000, 0x20000, "o1", 0},
                 {0, 0x10, 0x50000, 0x20000, "o0", 0}, {0, 0, 0x30000, 0x20000, "f", 0}};
    for (unsigned n = 1; n <= 4; ++n) {
        merged(r, n, r[n - 1].at, 0);
        for (unsigned k = 0; k < n; ++k)
            image(r[k].at, usual, COUNT(usual), START);
        size = 0xb0000;
        CHECK_EQ(scan(0), GUEST_OK);
        CHECK_EQ(f.app, r[n - 1].at);
        CHECK_EQ(f.parts, 1); /* The settings that it does not ask for. */
    }
    /* The factory one lies behind the file's end. */
    r[3].at = 0xb0000;
    merged(r, 4, 0x50000, 0);
    CHECK_EQ(scan(0), GUEST_OK);
    CHECK_EQ(f.app, 0x50000);

    /* Not all of the file came. */
    merged(table, COUNT(table), 0x10000, 0x50000);
    guest_file_begin(&f, size);
    CHECK(guest_file_feed(&f, file, size - 4096));
    CHECK_EQ(guest_file_end(&f), GUEST_DAMAGED);

    /* A table without its MD5, as the first versions wrote it. */
    merged(table, COUNT(table), 0x10000, 0);
    rows(table, COUNT(table), false);
    CHECK_EQ(scan(0), GUEST_OK);
}

/* One change to an application alone, with the sums right for it. */
static void changed(uint32_t at, uint8_t value, guest_error_t want)
{
    alone();
    file[at] = value;
    reseal();
    CHECK_EQ(scan(0), want);
}

static void segments(const seg_t *s, unsigned n, uint32_t entry, guest_error_t want)
{
    size = image(0, s, n, entry);
    CHECK_EQ(scan(0), want);
}
#define SEGMENTS(want, entry, ...) \
    segments((const seg_t[]){__VA_ARGS__}, COUNT(((const seg_t[]){__VA_ARGS__})), entry, want)

static void bad_files(void)
{
    changed(0, 0xe8, GUEST_NOT_FIRMWARE);
    changed(0, 0xe9, GUEST_OK);
    changed(12, 0, GUEST_OTHER_CHIP);  /* ESP32 */
    changed(12, 5, GUEST_OTHER_CHIP);  /* ESP32-C3 */
    changed(13, 1, GUEST_OTHER_CHIP);
    changed(16, 1, GUEST_OTHER_CHIP);  /* Revision 2.56. */
    changed(15, 99, GUEST_OK);
    changed(23, 0, GUEST_UNSUPPORTED); /* No digest. */
    alone();
    file[1] = 0;
    CHECK_EQ(scan(0), GUEST_NOT_FIRMWARE);
    file[1] = 17;
    CHECK_EQ(scan(0), GUEST_NOT_FIRMWARE);

    /* Places. The bounds themselves are allowed. */
    const seg_t code = {0x40374000, 0x2000};
    SEGMENTS(GUEST_UNSUPPORTED, START, code); /* All RAM: a second stage without a table. */
    const seg_t text = {0x42000020, 0x40};
    SEGMENTS(GUEST_OK, START, text, code);
    SEGMENTS(GUEST_OK, 0x40374000, text, code);
    SEGMENTS(GUEST_UNSUPPORTED, 0x40376000, text, code);
    SEGMENTS(GUEST_UNSUPPORTED, 0x42000020, text, code);
    SEGMENTS(GUEST_OK, START, text, code, {0x3fcdc600, 0x100});
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x3fcdc600, 0x104});
    SEGMENTS(GUEST_OK, START, text, code, {0x403cc600, 0x100});
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x403cc600, 0x104});
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x3fc87ffc, 0x100});
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x40370000, 0x100});
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x60000000, 0x10});
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x3fcd0002, 0x10});
    SEGMENTS(GUEST_OK, START, text, code, {0x50000000, 0x2000});
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x50000000, 0x2004});
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x600ffffc, 8});
    /* Over another one, also by the other bus: 0x403a0000 is 0x3fcb0000. */
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x40375ffc, 0x100});
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x403a0000, 0x100}, {0x3fcb00fc, 0x100});
    SEGMENTS(GUEST_OK, START, text, code, {0x403a0000, 0x100}, {0x3fcb0100, 0x100});
    /* Two of a kind, both windows on one page, and the page that is taken. */
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x42010020, 0x40});
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x3c000020, 0x40});
    SEGMENTS(GUEST_OK, START, text, code, {0x3c010020, 0x40});
    SEGMENTS(GUEST_UNSUPPORTED, START, text, code, {0x3dff0020, 0x40});
    /* A mapped one that is not at its place in a page of flash. */
    alone();
    uint32_t p = 24;
    while (guest_word(file + p) != 0x3c010020)
        p += 8 + guest_word(file + p + 4);
    word(p, 0x3c010024);
    reseal();
    CHECK_EQ(scan(0), GUEST_UNSUPPORTED);
    word(p, 0x3c010020);
    alone(); /* Not whole words. */
    p = 24;
    while (guest_word(file + p) != 0x600fe000)
        p += 8 + guest_word(file + p + 4);
    word(p + 4, 0xe);
    reseal();
    CHECK_EQ(scan(0), GUEST_DAMAGED);

    /* Any wrong byte of what is loaded, and any missing end. */
    alone();
    for (uint32_t at = 0; at < size; at += at < 64 || size - at < 64 ? 1 : 997) {
        for (unsigned bit = 0; bit < 8; ++bit) {
            file[at] ^= (uint8_t)(1 << bit);
            CHECK(scan(4096) != GUEST_OK);
            file[at] ^= (uint8_t)(1 << bit);
        }
    }
    uint32_t whole = size;
    for (size = 0; size < whole; size += size < 100 || whole - size < 100 ? 1 : 997)
        CHECK(scan(4096) != GUEST_OK);
    CHECK_EQ(scan(4096), whole == size ? GUEST_OK : GUEST_DAMAGED);
    /* The checksum alone is wrong. */
    alone();
    file[size - 33] ^= 1;
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    s3_sha256_add(&hash, file, size - 32);
    s3_sha256_end(&hash, file + size - 32);
    CHECK_EQ(scan(0), GUEST_DAMAGED);
}

static void bad_table(unsigned row, unsigned at, uint8_t value, guest_error_t want)
{
    merged(table, COUNT(table), 0x10000, 0);
    file[0x8000 + row * 32 + at] = value;
    CHECK(scan(0) != GUEST_OK); /* The MD5 tells. */
    merged(table, COUNT(table), 0x10000, 0);
    rows(table, COUNT(table), false);
    file[0x8000 + row * 32 + at] = value;
    CHECK_EQ(scan(0), want);
}

static void bad_tables(void)
{
    bad_table(1, 0, 0xab, GUEST_DAMAGED);
    bad_table(4, 5, 0x04, GUEST_DAMAGED);  /* 0x50400: no sector. */
    bad_table(4, 6, 0x01, GUEST_DAMAGED);  /* Over the application. */
    bad_table(4, 6, 0x00, GUEST_DAMAGED);  /* Before the end of the table. */
    bad_table(0, 11, 0xff, GUEST_DAMAGED); /* Longer than any flash. */
    bad_table(0, 10, 0x01, GUEST_DAMAGED); /* Over the application. */
    bad_table(2, 6, 0x02, GUEST_NOT_FIRMWARE);
    bad_table(4, 28, 1, GUEST_ENCRYPTED);
    bad_table(5, 5, 0x04, GUEST_DAMAGED);  /* No sector, and over nothing. */
    bad_table(0, 14, 'x', GUEST_OK);       /* A name, which only the MD5 knows. */
    merged(table, COUNT(table), 0x10000, 0);
    row_t locked[COUNT(table)];
    memcpy(locked, table, sizeof locked);
    locked[5].at = 0xfffff000; /* It would end at 0x2000. */
    rows(locked, COUNT(table), true);
    CHECK_EQ(scan(0), GUEST_DAMAGED);
    memcpy(locked, table, sizeof locked);
    locked[2].flags = 1;
    rows(locked, COUNT(table), true);
    CHECK_EQ(scan(0), GUEST_ENCRYPTED);
    rows(table, 2, true); /* No application. */
    CHECK_EQ(scan(0), GUEST_UNSUPPORTED);
    memset(file + 0x8000, 0xff, 0xc00);
    CHECK_EQ(scan(0), GUEST_UNSUPPORTED);
    /* The table fills its room, without an end. */
    static row_t full[96];
    for (unsigned i = 0; i < 96; ++i)
        full[i] = (row_t){0, (uint8_t)(0x10 + i % 16), 0x10000 + i * 0x10000, 0x20000, "o", 0};
    merged(full, 90, 0x10000, 0);
    rows(full, 96, false);
    CHECK_EQ(scan(0), GUEST_OK);
    /* More data partitions than there is room for. */
    row_t many[GUEST_PARTS + 2] = {{0, 0, 0x10000, 0x20000, "app", 0}};
    for (unsigned i = 0; i <= GUEST_PARTS; ++i)
        many[i + 1] = (row_t){1, 0x40, 0x100000 + i * 0x1000, 0x1000, "d", 0};
    merged(many, GUEST_PARTS + 1, 0x10000, 0);
    CHECK_EQ(scan(0), GUEST_OK);
    merged(many, GUEST_PARTS + 2, 0x10000, 0);
    CHECK_EQ(scan(0), GUEST_UNSUPPORTED);
    /* An application longer than its partition. */
    row_t tight[] = {{0, 0, 0x10000, 0x10000, "app", 0}};
    merged(tight, 1, 0x10000, 0);
    CHECK_EQ(scan(0), GUEST_DAMAGED);
}

/* --- The plan --- */

static uint32_t rounded(uint32_t n)
{
    return (n + 4095) & ~4095u;
}

/* What holds for any plan. */
static void sound_plan(uint32_t end)
{
    uint32_t at = GUEST_AT + rounded(f.image.size);
    for (unsigned i = 0; i < f.parts; ++i) {
        const guest_part_t *p = &f.part[i];
        CHECK_EQ(p->to, at);
        CHECK(p->bytes && p->bytes % 4096 == 0 && p->bytes >= p->held);
        if (p->subtype == 2)
            CHECK(p->bytes >= 0x5000);
        if (p->held || p->subtype < 0x81 || p->subtype > 0x83)
            CHECK(p->bytes >= p->size);
        at += p->bytes;
    }
    CHECK_EQ(guest_end(&f), at);
    CHECK(at <= end && end <= GUEST_END);
}

static void plans(void)
{
    alone();
    CHECK_EQ(scan(0), GUEST_OK);
    uint32_t app = GUEST_AT + rounded(size);
    CHECK_EQ(guest_least(&f), app + 0x5000 + 0x10000);
    CHECK_EQ(guest_most(&f), app + 0x5000 + 0x100000);
    CHECK_EQ(guest_place(&f, guest_least(&f)), GUEST_OK);
    sound_plan(guest_least(&f));
    CHECK_EQ(guest_end(&f), guest_least(&f));
    CHECK_EQ(guest_place(&f, guest_least(&f) - 4096), GUEST_TOO_LARGE);
    CHECK_EQ(guest_place(&f, GUEST_END), GUEST_OK);
    CHECK_EQ(guest_end(&f), guest_most(&f)); /* Not more than it asks for. */
    CHECK_EQ(guest_place(&f, GUEST_END + 4096), GUEST_TOO_LARGE);
    CHECK_EQ(guest_place(&f, GUEST_END - 1), GUEST_TOO_LARGE);

    /* Two empty file systems share. The small one asks for 12 KB. */
    merged(table, COUNT(table), 0x10000, 0);
    CHECK_EQ(scan(0), GUEST_OK);
    CHECK_EQ(guest_least(&f), GUEST_AT + rounded(f.image.size) + 0x5000 + 0x10000 + 0x3000);
    for (uint32_t end = guest_least(&f); end <= GUEST_END; end += 0x11000) {
        CHECK_EQ(guest_place(&f, end), GUEST_OK);
        sound_plan(end);
        CHECK_EQ(f.part[2].bytes, 0x3000);
    }
    CHECK_EQ(guest_place(&f, GUEST_END), GUEST_OK);
    /* A full one keeps its size, or the file is too large. */
    file[0x3effff] = 1;
    size = 0x3f3000;
    CHECK_EQ(scan(0), GUEST_OK);
    CHECK_EQ(f.part[1].held, 0x3a0000);
    CHECK_EQ(guest_least(&f), GUEST_AT + rounded(f.image.size) + 0x5000 + 0x3a0000 + 0x3000);
    CHECK_EQ(guest_place(&f, GUEST_END), GUEST_OK);
    sound_plan(GUEST_END);
    /* Sizes that would wrap. */
    row_t wide[] = {{0, 0, 0x10000, 0x20000, "app", 0}, {1, 0x82, 0x30000, 0xfffcffff, "a", 0}, {1, 2, 0x9000, 0x7000, "n", 0}};
    merged(wide, 3, 0x10000, 0);
    CHECK_EQ(scan(0), GUEST_OK);
    CHECK_EQ(guest_place(&f, GUEST_END), GUEST_OK);
    sound_plan(GUEST_END);
    wide[1].subtype = 0x40;
    merged(wide, 3, 0x10000, 0);
    CHECK_EQ(scan(0), GUEST_OK);
    CHECK_EQ(guest_place(&f, GUEST_END), GUEST_TOO_LARGE);
}

/* Random changes: nothing is read or written outside (the sanitizers), and
 * what is accepted has a sound plan. */
static void fuzz(void)
{
    unsigned taken = 0;
    for (unsigned round = 0; round < 6000; ++round) {
        bool one = round % 3 == 0;
        if (one)
            alone();
        else
            merged(table, COUNT(table), 0x10000, 0);
        uint32_t from = one ? 0 : round % 3 == 1 ? 0x8000 : 0x10000;
        for (unsigned k = 1 + (unsigned)rand() % 4; k--;) {
            uint32_t at = from + (uint32_t)rand() % (from == 0x8000 ? COUNT(table) * 32 : 32);
            if (rand() % 2)
                file[at] = (uint8_t)rand();
            else
                word(at & ~3u, (uint32_t[]){0, UINT32_MAX, 0x7fffffff, 0xfffffff8, 0x10000, size}[rand() % 6]);
        }
        if (one)
            reseal();
        else if (from == 0x8000 && rand() % 2)
            memset(file + 0x8000 + COUNT(table) * 32, 0xff, 32); /* Without the MD5. */
        if (rand() % 8 == 0)
            size = (uint32_t)rand() % size;
        if (scan(0) == GUEST_OK && guest_place(&f, GUEST_END) == GUEST_OK) {
            sound_plan(GUEST_END);
            ++taken;
        }
    }
    CHECK(taken > 100); /* Or it tests nothing but refusals. */
}

/* --- Flash with a power cut --- */

static uint8_t flash[8 << 20], first[8 << 20];
static unsigned change, cut_at, partial; /* The change that is cut, and where. */
static bool power;

static bool ok(uint32_t at, unsigned n, bool writing)
{
    bool in = at < sizeof flash && n <= sizeof flash - at && !(at % 4) && !(n % 4);
    if (writing)
        in = in && ((at >= 0x8000 && at + n <= 0x9000) || (at >= 0xa000 && at + n <= 0xb000) ||
                    (at >= 0xf000 && at + n <= 0x10000) || (at >= GUEST_AT && at + n <= GUEST_END));
    CHECK(in);
    return in && power;
}

static bool flash_read(uint32_t at, void *to, unsigned n)
{
    if (!ok(at, n, false) || n > 256)
        return false;
    memcpy(to, flash + at, n);
    return true;
}

static unsigned done(unsigned n)
{
    if (++change != cut_at)
        return n;
    power = false;
    return partial == 0 ? 0 : partial == 1 ? n / 2 : n;
}

static bool flash_program(uint32_t at, const void *from, unsigned n)
{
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

static bool flash_erase(uint32_t at)
{
    CHECK_EQ(at % 4096, 0);
    if (!ok(at, 4096, true))
        return false;
    memset(flash + at, 0xff, done(4096));
    return power;
}

static const ota_io_t io = {flash_read, flash_program, flash_erase};

/* SumiOS in flash, and rubbish where a guest will be. */
static void sumios(void)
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

static bool installed(uint32_t piece)
{
    guest_install_t in;
    if (!guest_install_begin(&in, &f, &io, "Name of the file.bin"))
        return false;
    for (uint32_t at = 0; at < size; at += piece)
        if (!guest_install_feed(&in, file + at, piece < size - at ? piece : size - at))
            return false;
    uint32_t left = guest_install_left(&in);
    int more;
    while ((more = guest_install_erase(&in)) > 0) {
        CHECK_EQ(guest_install_left(&in), left - 1);
        --left;
    }
    if (more)
        return false;
    CHECK_EQ(left, 0);
    return guest_install_end(&in);
}

/* What no guest may change, whatever happens. */
static void untouched(void)
{
    CHECK(!memcmp(flash, first, 0x8000));
    CHECK(!memcmp(flash + 0x9000, first + 0x9000, 0x1000));
    CHECK(!memcmp(flash + 0xb000, first + 0xb000, 0x4000));
    CHECK(!memcmp(flash + 0x10000, first + 0x10000, GUEST_AT - 0x10000));
    CHECK(!memcmp(flash + GUEST_END, first + GUEST_END, sizeof flash - GUEST_END));
}

static void whole_guest(void)
{
    guest_record_t r;
    CHECK_EQ(guest_look(&io, &r), GUEST_HERE);
    CHECK_EQ(r.at, GUEST_AT);
    CHECK_EQ(r.size, f.image.size);
    CHECK_EQ(r.end, guest_end(&f));
    CHECK(!strcmp(r.name, "Name of the file.bin"));
    CHECK(!memcmp(flash + GUEST_AT, file + f.app, f.image.size));
    for (unsigned i = 0; i < f.parts; ++i) {
        const guest_part_t *p = &f.part[i];
        if (p->held)
            CHECK(!memcmp(flash + p->to, file + p->at, p->held));
        for (uint32_t k = p->held; k < p->bytes; ++k)
            if (flash[p->to + k] != 0xff) {
                CHECK(false);
                break;
            }
    }
    for (uint32_t i = 0xa000; i < 0xb000; ++i)
        if (flash[i] != 0xff) {
            CHECK(false); /* A system B that is none. */
            break;
        }
    /* The table, read as ESP-IDF reads it. */
    const uint8_t *e = flash + 0x8000;
    svc_md5_t m;
    svc_md5_begin(&m);
    CHECK(e[0] == 0xaa && e[1] == 0x50 && e[2] == 0 && e[3] == 0);
    CHECK_EQ(guest_word(e + 4), GUEST_AT);
    CHECK_EQ(guest_word(e + 8), rounded(f.image.size));
    svc_md5_add(&m, e, 32);
    for (unsigned i = 0; i < f.parts; ++i) {
        e += 32;
        CHECK(e[0] == 0xaa && e[1] == 0x50 && e[2] == 1 && e[3] == f.part[i].subtype);
        CHECK_EQ(guest_word(e + 4), f.part[i].to);
        CHECK_EQ(guest_word(e + 8), f.part[i].bytes);
        CHECK(!memcmp(e + 12, f.part[i].name, 16));
        CHECK_EQ(guest_word(e + 28), f.part[i].flags);
        svc_md5_add(&m, e, 32);
    }
    uint8_t md5[16];
    svc_md5_end(&m, md5);
    e += 32;
    CHECK(e[0] == 0xeb && e[1] == 0xeb && !memcmp(e + 16, md5, 16));
    CHECK_EQ(e[32], 0xff);
}

static bool no_guest(void)
{
    guest_record_t r;
    bool none = guest_look(&io, &r) == GUEST_NONE;
    CHECK(!memcmp(flash + 0x8000, first + 0x8000, GUEST_TABLE_BYTES));
    return none;
}

/* A small guest that has all kinds of partitions, so that every change can
 * be cut in turn. */
static void small_guest(uint32_t end)
{
    static const row_t r[] = {{1, 2, 0x9000, 0x3000, "nvs", 0}, {1, 0x40, 0xc000, 0x1800, "mine", 2},
                              {0, 0, 0x10000, 0x20000, "app", 0}, {1, 0x83, 0x30000, 0x400000, "littlefs", 0}};
    merged(r, COUNT(r), 0x10000, 0x31000);
    file[0xc001] = 3;
    CHECK_EQ(scan(0), GUEST_OK);
    CHECK_EQ(guest_place(&f, end ? end : guest_least(&f)), GUEST_OK);
    sound_plan(guest_end(&f));
}

static void restart(void)
{
    power = true;
    cut_at = 0;
}

static void writes(void)
{
    small_guest(0);
    sumios();
    CHECK(installed(4096));
    whole_guest();
    untouched();
    unsigned changes = change;
    CHECK(changes > 100);
    /* Again over the first one is a mistake of the caller. */
    CHECK(!installed(4096));
    whole_guest();
    /* Not the same file the second time. */
    static const uint32_t places[] = {0x10000 + 200, 0xc001};
    for (unsigned i = 0; i < COUNT(places); ++i) {
        sumios();
        file[places[i]] ^= 4;
        CHECK(!installed(333));
        file[places[i]] ^= 4;
        CHECK(guest_tidy(&io));
        CHECK(no_guest());
    }
    sumios();
    CHECK(installed(1));
    whole_guest();

    /* A cut at every change, before, in and after it. */
    unsigned kept = 0;
    for (partial = 0; partial < 3; ++partial)
        for (unsigned at = 1; at <= changes; ++at) {
            sumios();
            cut_at = at;
            bool said = installed(4096);
            CHECK(!said && !power);
            restart();
            CHECK(guest_tidy(&io));
            guest_record_t r;
            if (guest_look(&io, &r) == GUEST_HERE) {
                whole_guest();
                ++kept;
            } else {
                CHECK(no_guest());
            }
            untouched();
        }
    CHECK_EQ(kept, 1); /* After the last change alone. */
}

/* Every page of the library that the guest had is free. */
static void free_pages(uint32_t end)
{
    for (uint32_t at = GUEST_LIBRARY; at < end; at += GUEST_PAGE)
        CHECK_EQ(guest_word(flash + at), 0);
}

static void removal(void)
{
    static uint8_t with[sizeof flash];
    uint32_t end = GUEST_LIBRARY + 2 * GUEST_PAGE + 4096;
    small_guest(end);
    sumios();
    CHECK(installed(65536));
    CHECK_EQ(guest_end(&f), end);
    guest_record_t r;
    CHECK_EQ(guest_look(&io, &r), GUEST_HERE);
    CHECK_EQ(guest_pages(&r), 3);
    memcpy(with, flash, sizeof with);
    change = 0;
    CHECK(guest_remove(&io));
    unsigned changes = change;
    CHECK(no_guest());
    free_pages(end);
    untouched();
    /* Cut, and the start after it cut again, at every change. */
    for (partial = 0; partial < 3; ++partial)
        for (unsigned at = 1; at <= changes; ++at)
            for (unsigned again = 0; again <= changes; ++again) {
                memcpy(flash, with, 0x10000);
                for (uint32_t a = GUEST_LIBRARY; a < end; a += GUEST_PAGE)
                    memcpy(flash + a, with + a, 4096);
                power = true;
                change = 0;
                cut_at = at;
                CHECK(!guest_remove(&io));
                power = true;
                change = 0;
                cut_at = again;
                guest_tidy(&io);
                restart();
                CHECK(guest_tidy(&io));
                if (guest_look(&io, &r) == GUEST_HERE) {
                    CHECK(at == 1 && !partial); /* Nothing was written. */
                    whole_guest();
                } else {
                    CHECK(no_guest());
                    free_pages(end);
                }
                if (!again)
                    untouched();
            }

    /* SumiOS installed anew, with a library of its own: only the record goes. */
    memcpy(flash, with, sizeof flash);
    memcpy(flash + 0x8000, first + 0x8000, 4096);
    restart();
    CHECK_EQ(guest_look(&io, &r), GUEST_NONE);
    memcpy(first, flash, sizeof first);
    memset(first + 0xf000, 0xff, 4096);
    CHECK(guest_tidy(&io));
    CHECK(!memcmp(first, flash, sizeof first));
    /* A sector that says nothing to this code stays as it is. */
    sumios();
    memset(flash + 0xf000, 0x5a, 4096);
    memcpy(first, flash, sizeof first);
    CHECK(guest_tidy(&io));
    CHECK(!memcmp(first, flash, sizeof first));
    /* No reading, no conclusion. */
    memcpy(flash, with, sizeof flash);
    power = false;
    CHECK_EQ(guest_look(&io, &r), GUEST_UNKNOWN);
    CHECK(!guest_tidy(&io) && !guest_remove(&io));
    CHECK(!memcmp(with, flash, sizeof with));
    power = true;
}

static void records(void)
{
    small_guest(0);
    sumios();
    CHECK(installed(65536));
    guest_record_t r, bad;
    memcpy(&r, flash + 0xf000, sizeof r);
    CHECK(guest_record_sound(&r));
    for (unsigned bit = 0; bit < sizeof r * 8; ++bit) {
        bad = r;
        ((uint8_t *)&bad)[bit / 8] ^= (uint8_t)(1 << bit % 8);
        CHECK(!guest_record_sound(&bad));
    }
    /* Whole, but it says what no guest may have. */
#define SAYS(field, value) \
    do { \
        bad = r; \
        bad.field = (value); \
        guest_record_seal(&bad); \
        CHECK(!guest_record_sound(&bad)); \
    } while (0)
    SAYS(at, 0x20000);
    SAYS(end, GUEST_END + 4096);
    SAYS(end, GUEST_AT - 4096);
    SAYS(end, r.end + 1);
    SAYS(size, r.end - r.at + 1);
    SAYS(size, 0);
    SAYS(name[GUEST_NAME - 1], 'x');
    /* A long name is cut between two letters. */
    guest_install_t in;
    sumios();
    char name[80];
    memset(name, 'a', sizeof name);
    memcpy(name + 62, "\xc5\x82", 3);
    CHECK(guest_install_begin(&in, &f, &io, name));
    CHECK_EQ(strlen(in.name), 62);
}

/* --- The start --- */

static guest_way_t next(uint32_t word, uint32_t cause, uint32_t now, uint32_t want)
{
    uint32_t to = 0x12345678;
    guest_way_t way = guest_next(word, cause, now, &to);
    CHECK_EQ(to, want);
    return way;
}

static void starts(void)
{
    uint32_t ask = guest_word_make(GUEST_ASKED, 0, 0);
    uint32_t back = guest_word_make(GUEST_BACK, 0, GUEST_BACK_STOPPED);
    for (uint32_t cause = 0; cause < 64; ++cause) {
        bool stop = cause == 3 || (cause >= 7 && cause <= 9) || cause == 11 || cause == 12 || cause == 13 || cause == 17;
        uint32_t runs = guest_word_make(GUEST_RUNS, 1, 500);
        CHECK_EQ(next(ask, cause, 500, stop ? runs : 0), stop ? GUEST_TO_GUEST : GUEST_TO_SYSTEM);
        /* Its own restart soon after, and from deep sleep. */
        uint32_t second = cause == 5 ? guest_word_make(GUEST_RUNS, 1, 510) : stop ? guest_word_make(GUEST_RUNS, 2, 510) : 0;
        CHECK_EQ(next(runs, cause, 510, second), second ? GUEST_TO_GUEST : GUEST_TO_SYSTEM);
        CHECK_EQ(next(back, cause, 510, stop ? back : 0), GUEST_TO_SYSTEM);
    }
    /* Three short runs. A long one or a sleep between them starts anew. */
    uint32_t w = guest_word_make(GUEST_RUNS, 3, 0xfff0);
    CHECK_EQ(next(w, 12, 0x10000 + 0x0f, back), GUEST_TO_RESTART);
    CHECK_EQ(next(w, 12, 0x10000 + 0x30, guest_word_make(GUEST_RUNS, 1, 0x30)), GUEST_TO_GUEST);
    CHECK_EQ(next(w, 5, 0x10000, guest_word_make(GUEST_RUNS, 1, 0)), GUEST_TO_GUEST);
    /* A word that is not from here, any wrong bit of the tag among them. */
    for (unsigned bit = 20; bit < 32; ++bit)
        CHECK_EQ(next(ask ^ 1u << bit, 3, 0, 0), GUEST_TO_SYSTEM);
    CHECK_EQ(next(0x5b700000, 3, 0, 0), GUEST_TO_SYSTEM);
}

int main(void)
{
    srand(1);
    good_files();
    bad_files();
    bad_tables();
    plans();
    fuzz();
    records();
    writes();
    removal();
    starts();
    TEST_END();
}
