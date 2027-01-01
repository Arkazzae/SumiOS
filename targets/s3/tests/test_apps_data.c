/* Data of an app in the vacant pages of the library (card/apps.c, for
 * os_flash_add), on the host: what is given and refused, what is written again
 * and where, flash that fails, the Portal's package beside it, and a power cut
 * in every single change with data that would like to be a package. The flash
 * counts how often each sector was erased. */
#include <string.h>
#include "test.h"
#include "card/apps.h"
#include "card/files.h"
#include "tests/nor.h"
#include "boot/loader/sha256.h"
#include "sumios/flash.h"

/* --- No card --- */

os_error_t os_error(void) { return OS_NO_CARD; }
os_folder_t *os_folder_open(const char *path) { (void)path; return NULL; }
bool os_folder_next(os_folder_t *folder, os_entry_t *entry) { (void)folder, (void)entry; return false; }
void os_folder_close(os_folder_t *folder) { (void)folder; }
os_file_t *os_open(const char *path, os_mode_t mode) { (void)path, (void)mode; return NULL; }
size_t os_read(os_file_t *file, void *data, size_t size) { (void)file, (void)data, (void)size; return 0; }
bool os_close(os_file_t *file) { (void)file; return true; }
void s3_files_release(void) {}

/* --- The board: a partition in memory --- */

enum { PAGES = 12, SHELF = PAGES - 1, PAGE = OS_APP_PAGE, SECTOR = CATALOG_SECTOR, BYTES = PAGES * PAGE };
static _Alignas(16) uint8_t part[BYTES];
static unsigned programs, erases, worn[BYTES / SECTOR];
static bool sticks;            /* A bit of every program stays as it was. */
static long fails = -1;        /* The change that the chip refuses, counted down. */

/* The power goes in the change that `cut` counts down to, and leaves one of
 * these. The first word is the one of the page that the change is in, and
 * `near` the value between before and after that comes closest to a
 * package. An erase clears a sector before it sets it, so there it can be any. */
typedef enum {
    NOTHING, HALF, ALL,
    NEAR_OLD, /* The first word near, and the rest as before. */
    NEAR_NEW, /* The first word near, and the rest as after it. */
    MIXED,    /* From here on each bit is either, by a seed. */
    TEARS = MIXED + 6,
} tear_t;
static long cut = -1;
static tear_t tear;
static bool dead;

static uint32_t noise(void)
{
    static uint32_t x = 1;
    x ^= x << 13;
    x ^= x >> 17;
    return x ^= x << 5;
}

/* Changes the flash at `at` to `to`. False once the power is gone. */
static bool change(uint32_t at, const uint8_t *to, unsigned n, bool erase)
{
    uint8_t old[SECTOR];
    if (dead || (fails >= 0 && !fails--))
        return false;
    memcpy(old, part + at, n);
    memcpy(part + at, to, n);
    if (cut < 0 || cut--)
        return true;
    dead = true;
    if (tear == NOTHING || tear == NEAR_OLD)
        memcpy(part + at, old, n);
    if (tear == HALF)
        memcpy(part + at + n / 2, old + n / 2, n - n / 2);
    for (unsigned i = 0; tear >= MIXED && i < n; ++i) {
        uint8_t take = (uint8_t)(noise() >> 7) & (tear & 1 ? (uint8_t)(noise() >> 9) : 0xff);
        part[at + i] = (uint8_t)((to[i] & take) | (old[i] & ~take));
    }
    if ((tear == NEAR_OLD || tear == NEAR_NEW) && !(at % PAGE)) {
        uint32_t want = OS_PACKAGE_MAGIC, a, b;
        memcpy(&a, old, 4);
        memcpy(&b, to, 4);
        want = erase ? want : (a & b) | ((a ^ b) & want);
        memcpy(part + at, &want, 4);
    }
    return false;
}

static bool part_read(uint32_t at, void *out, unsigned n)
{
    CHECK(at % 4 == 0 && n % 4 == 0 && n <= S3_PAGE && at + n <= BYTES);
    memcpy(out, part + at, n);
    return !dead;
}

static bool part_program(uint32_t at, const void *bytes, unsigned n)
{
    CHECK(at % 4 == 0 && n % 4 == 0 && n && n <= S3_PAGE - at % S3_PAGE && at + n <= BYTES);
    uint8_t to[S3_PAGE];
    memcpy(to, bytes, n);
    for (unsigned i = 0; i < n; ++i)
        to[i] &= part[at + i];
    if (sticks)
        to[n / 2] ^= 4;
    ++programs;
    return change(at, to, n, false);
}

static bool part_erase(uint32_t at)
{
    static uint8_t ones[SECTOR];
    CHECK(at % SECTOR == 0 && at < BYTES);
    memset(ones, 0xff, sizeof ones);
    ++erases;
    ++worn[at / SECTOR];
    return change(at, ones, SECTOR, true);
}

/* --- Packages --- */

enum { SMALL = 20000, LARGE = 2 * PAGE + 100 };
static _Alignas(4) uint8_t alpha[SMALL], beta[SMALL], big[LARGE], evil[2 * PAGE + 5000];

static void make(uint8_t *out, const char *id, const char *version, uint32_t size, uint8_t fill)
{
    os_package_t p = {
        .magic = OS_PACKAGE_MAGIC, .format = OS_PACKAGE_FORMAT, .header = sizeof p, .size = size,
        .api = SUMIOS_API, .needs = 3, .app = OS_APP_DATA + sizeof p, .code = sizeof p + 32, .code_end = size,
    };
    strcpy(p.id, id);
    strcpy(p.name, "Name");
    strcpy(p.version, version);
    memset(out, fill, size);
    memcpy(out, &p, sizeof p);
    ((os_package_t *)(void *)out)->crc = catalog_crc(0, out + 16, size - 16);
}

static bool named(const char *id, uint32_t size)
{
    return (!strcmp(id, "alpha") || !strcmp(id, "beta")) ? size == SMALL : !strcmp(id, "big") && size == LARGE;
}

static bool listed(const uint8_t *digest, uint32_t size, char *id)
{
    static const struct { const uint8_t *data; uint32_t size; } all[] = {{alpha, SMALL}, {beta, SMALL}, {big, LARGE}};
    for (unsigned i = 0; i < 3; ++i) {
        s3_sha256_t h;
        uint8_t sha[32];
        s3_sha256_begin(&h);
        s3_sha256_add(&h, all[i].data, all[i].size);
        s3_sha256_end(&h, sha);
        if (size == all[i].size && !memcmp(sha, digest, 32)) {
            strcpy(id, ((const os_package_t *)(const void *)all[i].data)->id);
            return true;
        }
    }
    return false;
}

static _Alignas(16) uint8_t state[S3_APPS_STATE], own[S3_APPS_STATE];
static bool app_open; /* It has the memory of the library. */
static unsigned fed;

static void *memory(void) { return app_open ? NULL : state; }
static void feed(void) { ++fed; }

static uint32_t next_random;
static bool real_random;
static uint32_t chance(void) { return real_random ? noise() : next_random; }

static const s3_apps_board_t board = {
    .flash = {part, PAGES, part_read, part_program, part_erase},
    .listed = listed, .named = named, .memory = memory, .working = feed, .random = chance,
};

/* The device starts again, perhaps after its power was cut. */
static void restart(void)
{
    cut = fails = -1;
    dead = sticks = false;
    s3_apps_data_end();
    app_open = false;
    s3_apps_start(&board, 200);
}

/* The app opens or closes. */
static void open_app(void) { app_open = true; }
static void close_app(void)
{
    s3_apps_data_end();
    app_open = false;
}

static void at_page(unsigned page, const uint8_t *package, uint32_t size)
{
    memcpy(part + page * PAGE, package, size);
}

/* An empty partition but for these pages, and a shelf that nobody may touch. */
static void fresh(void)
{
    memset(part, 0xff, sizeof part);
    memset(part + SHELF * PAGE, 0x5e, PAGE);
    memset(worn, 0, sizeof worn);
    s3_apps_taken(0);
    next_random = 0;
    real_random = false;
}

/* alpha in page 2 and big in 5 to 7: 2, 2 and 3 pages are vacant. */
static void usual(void)
{
    fresh();
    at_page(2, alpha, SMALL);
    at_page(5, big, LARGE);
    restart();
    CHECK_EQ(s3_apps_count(), 2);
    open_app();
}

/* The apps of usual(), the shelf and the order of things, whatever the data did. */
static bool apps_whole(void)
{
    unsigned page = 0;
    for (unsigned i = SHELF * PAGE; i < BYTES; ++i)
        if (part[i] != 0x5e)
            return false;
    return s3_apps_next(&page) == (const void *)(part + 2 * PAGE) &&
           s3_apps_next(&page) == (const void *)(part + 5 * PAGE) && !s3_apps_next(&page) &&
           !memcmp(part + 2 * PAGE, alpha, SMALL) && !memcmp(part + 5 * PAGE, big, LARGE);
}

/* --- Pieces --- */

static uint8_t bytes[BYTES];

static void fill(uint32_t seed)
{
    for (uint32_t i = 0; i < BYTES; ++i)
        bytes[i] = (uint8_t)((i + seed) * 2654435761u >> 24) ^ (uint8_t)(i >> 12);
}

/* Writes one as an app does, and checks each answer. NULL as soon as one is. */
static const uint8_t *piece_of(const uint8_t *from, uint32_t size)
{
    const uint8_t *first = NULL;
    if (!s3_apps_data_start(size))
        return NULL;
    for (uint32_t at = 0; at < size; at += SECTOR) {
        uint32_t n = size - at < SECTOR ? size - at : SECTOR;
        const uint8_t *p = s3_apps_data_add(from + at, n);
        if (!p)
            return NULL;
        CHECK(!first || p == first);
        first = p;
        CHECK(!memcmp(p + at, from + at, n));
    }
    CHECK(first && (first - part) % SECTOR == 0);
    for (unsigned i = 0; i < 16; ++i)
        CHECK_EQ(first[size + i], 0);
    return first;
}

static uint32_t longest(void)
{
    uint32_t most;
    s3_apps_data_room(&most);
    return most;
}

static uint32_t all(void)
{
    uint32_t most;
    return s3_apps_data_room(&most);
}

static unsigned page_of(const uint8_t *p) { return (unsigned)(p - part) / PAGE; }

static void rooms(void)
{
    fresh();
    restart();
    open_app();
    CHECK(longest() == SHELF * PAGE - 16 && all() == SHELF * PAGE - 16);
    usual();
    CHECK(longest() == 3 * PAGE - 16 && all() == 7 * PAGE - 16);
    /* The guest has the first page, and an old app the page of the shelf. */
    s3_apps_taken(1);
    CHECK(longest() == 3 * PAGE - 16 && all() == 6 * PAGE - 16);
    at_page(SHELF, beta, SMALL);
    CHECK(longest() == 3 * PAGE - 16 && all() == 6 * PAGE - 16);
    /* Full: nothing for data, whether the apps are on the card as well or not. */
    fresh();
    for (unsigned page = 0; page < SHELF; ++page) {
        static const char ids[] = "abcdefghijk";
        make(evil, (char[]){ids[page], 0}, "1.0", SMALL, 7);
        at_page(page, evil, SMALL);
    }
    restart();
    CHECK_EQ(s3_apps_count(), SHELF);
    open_app();
    unsigned before = programs + erases;
    CHECK(!longest() && !all() && !s3_apps_data_start(1) && !s3_apps_data_add(bytes, 1));
    CHECK_EQ(programs + erases, before);
    /* One goes, and there is a page. */
    close_app();
    CHECK(s3_apps_remove("d"));
    open_app();
    CHECK_EQ(longest(), PAGE - 16);
    fill(1);
    CHECK(page_of(piece_of(bytes, PAGE - 16)) == 3 && !longest() && !all());
    /* Without a board, as before the library has started. */
    s3_apps_start(NULL, 0);
    CHECK(!all() && !s3_apps_data_start(1) && !s3_apps_data_add(bytes, 1));
}

static void sizes(void)
{
    static const uint32_t some[] = {1, 3, 15, 16, 4079, 4080, 4081, 4095, 4096, 4097, PAGE - 17, PAGE - 16,
                                    PAGE - 15, PAGE - 1, PAGE, PAGE + 1, 2 * PAGE, 3 * PAGE - 16};
    for (unsigned i = 0; i < sizeof some / sizeof *some; ++i) {
        usual();
        fill(i);
        fed = 0;
        const uint8_t *p = piece_of(bytes, some[i]);
        CHECK(p && apps_whole());
        CHECK(!fed); /* An app that never returns is still noticed. */
        /* The rest of its pages is there for the next one. */
        uint32_t left = 7 * PAGE - (some[i] + 16 + SECTOR - 1) / SECTOR * SECTOR;
        CHECK_EQ(all(), left ? left - 16 : 0);
    }
    /* Several, until nothing fits. None harms another. */
    usual();
    const uint8_t *at[40];
    unsigned n = 0;
    fill(3);
    while (longest() >= 30000 && n < 40) {
        at[n] = piece_of(bytes + n * 100, 30000);
        CHECK(at[n]);
        ++n;
    }
    CHECK(n > 10 && !s3_apps_data_start(30000));
    for (unsigned i = 0; i < n; ++i)
        CHECK(!memcmp(at[i], bytes + i * 100, 30000) && !at[i][30000]);
    CHECK(apps_whole());
}

static void refusals(void)
{
    usual();
    fill(4);
    unsigned before = programs + erases;
    CHECK(!s3_apps_data_start(0) && !s3_apps_data_start(3 * PAGE - 15) && !s3_apps_data_start(UINT32_MAX));
    CHECK(!s3_apps_data_add(bytes, SECTOR));
    /* The wrong number of bytes ends the piece. */
    static const uint32_t wrong[] = {0, 1, SECTOR - 1, SECTOR + 1, 5000};
    for (unsigned i = 0; i < 5; ++i) {
        CHECK(s3_apps_data_start(5000) && !s3_apps_data_add(bytes, wrong[i]) && !s3_apps_data_add(bytes, SECTOR));
    }
    CHECK(s3_apps_data_start(5000) && !s3_apps_data_add(NULL, SECTOR) && !s3_apps_data_add(bytes, SECTOR));
    CHECK_EQ(programs + erases, before);
    CHECK_EQ(all(), 7 * PAGE - 16);
    /* Halfway too, and then its pages are vacant again. */
    CHECK(s3_apps_data_start(2 * PAGE) && s3_apps_data_add(bytes, SECTOR) && !s3_apps_data_add(bytes, 5));
    CHECK(!s3_apps_data_add(bytes, SECTOR) && all() == 7 * PAGE - 16);
    /* Nothing comes after the last byte. */
    const uint8_t *first = piece_of(bytes, 5000);
    CHECK(first && !s3_apps_data_add(bytes, 1) && !memcmp(first, bytes, 5000));
    /* A new start gives up the one before it, and leaves the finished one. */
    CHECK(s3_apps_data_start(PAGE) && s3_apps_data_add(bytes + 9, SECTOR));
    uint32_t left = all();
    const uint8_t *second = piece_of(bytes + 7, 6000);
    CHECK(second == first + 2 * SECTOR && !memcmp(first, bytes, 5000) && left < all());
    /* Closed: all of it is vacant. */
    close_app();
    open_app();
    CHECK(all() == 7 * PAGE - 16 && apps_whole());
}

/* A page of the web with a few scripts. Returns where the first one is. */
static const uint8_t *web_page(const uint32_t *script, unsigned count, uint32_t from)
{
    const uint8_t *first = NULL;
    for (unsigned i = 0; i < count; from += script[i++]) {
        const uint8_t *p = piece_of(bytes + from, script[i]);
        CHECK(p);
        first = first ? first : p;
    }
    return first;
}

static void same_again(void)
{
    static const uint32_t scripts[] = {9000, 70000, 4096, 100, 131056, 33};
    usual();
    fill(5);
    next_random = 1;
    const uint8_t *there = web_page(scripts, 6, 0);
    /* Later, elsewhere by chance, and after a restart: not one change. */
    for (unsigned i = 0; i < 4; ++i) {
        if (i == 2)
            restart();
        close_app();
        open_app();
        next_random = i;
        unsigned before = programs + erases;
        CHECK(web_page(scripts, 6, 0) == there && programs + erases == before);
    }
    /* Another script before them, in another place, and the others are found. */
    close_app();
    open_app();
    unsigned before = erases;
    memset(bytes, 'x', 9000);
    next_random = 0;
    CHECK(web_page(scripts, 6, 0) != there && erases - before == 3);
    /* One byte changed: one sector. */
    close_app();
    open_app();
    fill(6);
    piece_of(bytes, 2 * PAGE);
    close_app();
    open_app();
    before = erases;
    bytes[3 * SECTOR + 7] ^= 1;
    CHECK(piece_of(bytes, 2 * PAGE) && erases - before == 1);
    /* The same start, but shorter: it is no piece that ends there. */
    close_app();
    open_app();
    before = erases;
    CHECK(piece_of(bytes, 2 * PAGE - 1) && erases > before);
    /* Nothing is looked for in the pages that another piece has. */
    const uint8_t *one = piece_of(bytes, 5000), *two = piece_of(bytes, 5000);
    CHECK(one && two && one != two && apps_whole());
}

/* Every visit is another page, and the sectors wear alike. */
static void wear(void)
{
    enum { VISITS = 1500 };
    usual();
    real_random = true;
    memset(worn, 0, sizeof worn);
    for (unsigned i = 0; i < VISITS; ++i) {
        fill(1000 + i * 977);
        CHECK(piece_of(bytes, 20000 + noise() % 30000));
        close_app();
        open_app();
    }
    /* The piece starts at any of the 7 vacant pages, so the first sector of each
     * is erased by a seventh of the visits. */
    for (unsigned page = 0; page < PAGES; ++page) {
        bool used = page == 2 || (page >= 5 && page <= 7) || page == SHELF;
        unsigned n = worn[page * 16];
        CHECK(used ? !n : n > VISITS / 7 * 3 / 4 && n < VISITS / 7 * 5 / 4);
        for (unsigned k = 1; k < 16; ++k)
            CHECK(worn[page * 16 + k] <= n);
    }
    /* With one place for it there is no choice. */
    usual();
    next_random = 77;
    fill(8);
    CHECK_EQ(page_of(piece_of(bytes, 3 * PAGE - 16)), 8);
}

static void failures(void)
{
    /* The first erase, a program in the middle, a bit that sticks. */
    for (long k = 0; k < 40; ++k) {
        usual();
        fill(9);
        fails = k;
        CHECK(!piece_of(bytes, 9000) && !s3_apps_data_add(bytes, SECTOR));
        /* The next try is somewhere else and passes. */
        const uint8_t *p = piece_of(bytes, 9000);
        CHECK(p && page_of(p) == 1 && apps_whole());
    }
    usual();
    sticks = true;
    CHECK(!piece_of(bytes, 9000));
    sticks = false;
    CHECK(piece_of(bytes, 9000) && apps_whole());
    /* No place left is a refusal as well. */
    usual();
    for (unsigned i = 0; i < 7; ++i) {
        fails = 0;
        CHECK(!piece_of(bytes, 9000));
    }
    CHECK(!all() && !s3_apps_data_start(1) && apps_whole());
    close_app();
    open_app();
    CHECK_EQ(all(), 7 * PAGE - 16);
}

/* --- The Portal --- */

/* Its install of `package`, up to `size` bytes of it. */
static bool portal_add(s3_apps_add_t *a, const uint8_t *package, uint32_t from, uint32_t to)
{
    for (; from < to; from += SECTOR)
        if (!s3_apps_add(a, package + from, to - from < SECTOR ? to - from : SECTOR))
            return false;
    return true;
}

static void portal(void)
{
    s3_apps_add_t a;
    usual();
    fill(10);
    /* An app is open, but has no data: nothing is in the way. That the Portal
     * refuses then all the same is its own rule, see net/shop.c. */
    s3_apps_lend(own);
    CHECK_EQ(s3_apps_add_begin(&a, "beta", SMALL), S3_APPS_READY);
    CHECK(portal_add(&a, beta, 0, 2 * SECTOR));
    /* The app takes pages, and the install ends. */
    const uint8_t *p = piece_of(bytes, 3 * PAGE - 16);
    CHECK(p);
    unsigned before = programs + erases;
    s3_apps_add_t other;
    CHECK(!s3_apps_add(&a, beta + 2 * SECTOR, SECTOR) && s3_apps_add_end(&a) == S3_APPS_GONE);
    CHECK(s3_apps_add_begin(&other, "beta", SMALL) == S3_APPS_FULL &&
          s3_apps_add_start(&other, (const void *)beta, SECTOR, SMALL) == S3_APPS_FULL);
    CHECK_EQ(s3_apps_add_begin(&other, "gamma", SMALL), S3_APPS_FOREIGN);
    CHECK_EQ(programs + erases, before);
    /* Taking an app away does not touch the data, and its page is vacant. */
    CHECK(s3_apps_remove("alpha") && !memcmp(p, bytes, 3 * PAGE - 16));
    CHECK_EQ(longest(), 5 * PAGE - 16);
    /* The app closes, and the package comes again from its start, over data. */
    close_app();
    CHECK_EQ(s3_apps_add_begin(&a, "beta", SMALL), S3_APPS_READY);
    CHECK(portal_add(&a, beta, 0, SMALL) && s3_apps_add_end(&a) == S3_APPS_READY);
    CHECK_EQ(s3_apps_count(), 2);
    s3_apps_lend(NULL);
    /* No place of an app that came since is vacant. */
    open_app();
    CHECK(piece_of(bytes, PAGE));
    unsigned page = 0;
    const os_package_t *there = s3_apps_next(&page);
    CHECK(there && !strcmp(there->id, "beta") && !memcmp(there, beta, SMALL));
}

/* --- Data that would like to be a package --- */

/* After a power cut in the change that `cut` counts to: a start, and the apps
 * are the ones that were there. True when the cut came at all. */
static bool survives(void)
{
    bool came = dead;
    restart();
    CHECK(apps_whole() && s3_apps_count() == 2 && s3_apps_find("evil") < 0);
    open_app();
    CHECK_EQ(all(), 7 * PAGE - 16);
    return came;
}

static void hostile(void)
{
    static const uint32_t magic = OS_PACKAGE_MAGIC;
    usual();
    /* A whole package, newer than the app of that id which is there. */
    make(evil, "alpha", "99.0", SMALL, 0x33);
    unsigned before = programs + erases;
    CHECK(!piece_of(evil, SMALL) && programs + erases == before && all() == 7 * PAGE - 16);
    /* In the middle of a piece, where a page starts. */
    fill(11);
    memcpy(bytes + PAGE, evil, SMALL);
    CHECK(!piece_of(bytes, 2 * PAGE) && apps_whole() && all() == 7 * PAGE - 16);
    CHECK(!survives());
    /* Anywhere else it is data like any other. */
    memmove(bytes + 16, evil, SMALL);
    CHECK(piece_of(bytes, 2 * SECTOR) && apps_whole());
    /* A piece behind that one, with the package where the next page starts. */
    fill(12);
    memcpy(bytes + PAGE - 3 * SECTOR, evil, SMALL);
    CHECK(!piece_of(bytes, PAGE - 3 * SECTOR + SMALL) && apps_whole());
    /* The same bytes at the start of a page have it in the middle of one. */
    close_app();
    open_app();
    CHECK(piece_of(bytes, PAGE - 3 * SECTOR + SMALL) && apps_whole());
    /* A piece that ends within the word has zeros there. */
    usual();
    CHECK(!piece_of((const uint8_t *)&magic, 4) && piece_of((const uint8_t *)&magic, 3) && apps_whole());
}

/* Another firmware gets the first pages, and its installer erases them by
 * itself. So a header that was data is gone before. */
static void guest(void)
{
    static _Alignas(16) uint8_t work[S3_APPS_WORK];
    usual();
    for (int again = 0; again < 2; ++again) {
        make(evil, "evil", "99.0", SMALL, 0x44);
        evil[0] ^= 1;
        memcpy(bytes, evil, SMALL);
        memcpy(bytes + PAGE, evil, SMALL);
        open_app();
        CHECK(piece_of(bytes, PAGE + SMALL) == part);
        close_app();
        fails = again ? 1 : -1;
        CHECK_EQ(s3_apps_yield(2, false, work), again ? -1 : 0);
        fails = -1;
        for (unsigned i = 4; i < 256; ++i)
            CHECK(!part[i] && (again || !part[PAGE + i]));
        open_app();
        CHECK_EQ(all(), again ? 7 * PAGE - 16 : 5 * PAGE - 16);
        close_app();
        s3_apps_taken(0);
    }
    CHECK(apps_whole());
}

/* The header of a package behind words that are a bit away from its first
 * one, in both pages of a piece. The power goes in each change of writing it,
 * of writing other data over it, and of an install over it. */
static void cuts(void)
{
    enum { SIZE = PAGE + 300 };
    static uint8_t near[SIZE], plain[SIZE];
    unsigned tried = 0;
    fill(13);
    memcpy(plain, bytes, sizeof plain);
    for (unsigned bit = 0; bit < 32; bit += 5) {
        make(evil, "evil", "99.0", SMALL, 0x44);
        uint32_t word = OS_PACKAGE_MAGIC ^ 1u << bit;
        memcpy(evil, &word, 4);
        memset(near, 0x45, sizeof near);
        memcpy(near, evil, SMALL);
        memcpy(near + PAGE, evil, 300);
        for (int what = 0; what < 3; ++what)
            for (tear = NOTHING; tear < TEARS; ++tear)
                for (long k = 0;; ++k) {
                    /* Only the changes near the start of a page differ from each
                     * other, and the rest of it is tried with one bit alone. */
                    if (bit && k > 6 && k < 250)
                        k = 250;
                    usual();
                    if (what) {
                        CHECK(piece_of(near, SIZE));
                        CHECK(apps_whole());
                        close_app();
                    }
                    cut = k;
                    bool ended;
                    if (what < 2) {
                        open_app();
                        ended = piece_of(what ? plain : near, SIZE);
                    } else {
                        s3_apps_add_t a;
                        ended = s3_apps_add_begin(&a, "beta", SMALL) == S3_APPS_READY &&
                                portal_add(&a, beta, 0, SMALL / 2);
                    }
                    CHECK(ended == !dead);
                    ++tried;
                    if (!survives())
                        break;
                    /* What was left is no obstacle. */
                    if (k % 16 == 0)
                        CHECK(piece_of(plain, SIZE) && apps_whole());
                }
    }
    printf("      %u power cuts\n", tried);
}

int main(void)
{
    make(alpha, "alpha", "1.0", SMALL, 0x11);
    make(beta, "beta", "1.0", SMALL, 0x22);
    make(big, "big", "1.0", LARGE, 0x33);
    rooms();
    sizes();
    refusals();
    same_again();
    wear();
    failures();
    portal();
    hostile();
    guest();
    cuts();
    if (!test_failures)
        printf("ok    data of an app in vacant pages: room, sizes, refusals, the same again, wear, failures, the Portal, hostile bytes, a guest and power cuts\n");
    TEST_END();
}
