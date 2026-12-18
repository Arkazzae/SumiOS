/* The store without the device: an index read as it downloads, the version each system takes, and
 * an app written to the partition in memory as it downloads. The hash is a stand-in: what is tested
 * is that it is asked about the right bytes, and that nothing is installed before it agrees. */
#include <stdio.h>
#include <string.h>

#include "flash.h"
#include "system/listing.h"
#include "test.h"

enum { PAGES = 16, SIZE = PAGES * OS_APP_PAGE };

/* An index as tools/apps/publish.py writes it, for invented apps: fish and level with an icon in
 * two pieces, snake 1.1.0 for interface 3 and 1.0.0 for interface 2. */
static char index_text[4096];
static size_t index_size;
static link_app_t apps[LINK_APPS_MAX];

static void load(void)
{
    FILE *f = fopen("tests/data/listing.json", "rb");
    CHECK(f != NULL);
    if (f) {
        index_size = fread(index_text, 1, sizeof index_text - 1, f);
        fclose(f);
    }
}

/* Reads `text` in pieces of `piece` bytes. */
static int read_in(const char *text, size_t size, size_t piece, const char *language, unsigned api,
                   int max)
{
    listing_reader_t r;
    listing_start(&r, apps, max, language, api);
    for (size_t at = 0; at < size; at += piece)
        listing_feed(&r, (const uint8_t *)text + at, size - at < piece ? size - at : piece);
    return listing_end(&r);
}

static int read_index(const char *language, unsigned api)
{
    return read_in(index_text, index_size, index_size, language, api, LINK_APPS_MAX);
}

/* The index with the first `from` after `after` replaced by `to`. */
static int read_changed(const char *after, const char *from, const char *to)
{
    static char text[sizeof index_text + 64];
    const char *start = strstr(index_text, after), *at = start ? strstr(start, from) : NULL;
    CHECK(at != NULL);
    if (!at)
        return -2;
    size_t head = (size_t)(at - index_text), n = strlen(from), m = strlen(to);
    memcpy(text, index_text, head);
    memcpy(text + head, to, m);
    memcpy(text + head + m, at + n, index_size - head - n);
    return read_in(text, index_size - n + m, 1000, "en", 3, LINK_APPS_MAX);
}

static void hex_is(const uint8_t sha[32], const char *hex)
{
    char out[65];
    for (int i = 0; i < 32; i++)
        snprintf(out + 2 * i, 3, "%02x", sha[i]);
    CHECK(!strcmp(out, hex));
}

static void reading(void)
{
    CHECK_EQ(read_index("en", 3), 3);
    const link_app_t *fish = &apps[0], *level = &apps[1], *snake = &apps[2];
    CHECK(!strcmp(fish->id, "fish") && !strcmp(fish->name, "Fish"));
    CHECK(!strcmp(fish->summary, "All about fish"));
    CHECK(!strcmp(fish->version, "2.1.0") && fish->api == 2 && fish->size == 343);
    CHECK(!strcmp(fish->file, "store/fish/2.1.0.app"));
    hex_is(fish->sha256, "aec521651e79d2eeb7ac53316ab707f6b51e196bcdf33d2db2fadafed8cced4e");
    /* The icon of 206 bytes came in two pieces, and is a whole path. */
    CHECK_EQ(fish->icon_size, 206);
    CHECK(catalog_icon_end(fish->icon, fish->icon + 206) == fish->icon + 206);
    CHECK(!strcmp(level->name, "Level"));
    CHECK(!strcmp(snake->version, "1.1.0") && snake->api == 3 && snake->size == 132);
    CHECK_EQ(snake->icon_size, 9);
    CHECK(!strcmp(snake->file, "store/snake/1.1.0.app"));

    /* Names in the language of the device, and the own name where there is none. */
    CHECK_EQ(read_index("pl", 3), 3);
    CHECK(!strcmp(apps[0].name, "Wędkowanie") && !strcmp(apps[1].name, "Poziomica"));
    CHECK(!strcmp(apps[2].name, "Snake"));

    /* Pieces of any size give the same. */
    static link_app_t whole[3];
    read_index("en", 3);
    memcpy(whole, apps, sizeof whole);
    for (size_t piece = 1; piece < 40; piece += 3) {
        CHECK_EQ(read_in(index_text, index_size, piece, "en", 3, LINK_APPS_MAX), 3);
        CHECK(!memcmp(whole, apps, sizeof whole));
    }

    /* Fewer places than apps. */
    CHECK_EQ(read_in(index_text, index_size, 100, "en", 3, 2), 2);
    CHECK(!strcmp(apps[1].id, "level"));
}

/* Each system takes the newest version it runs, or shows the newest one. */
static void choosing(void)
{
    static catalog_t c = {
        .flash = flash, .pages = PAGES, .erase = flash_erase, .write = flash_write};
    static uint8_t p[1000];
    memset(flash, 0xff, SIZE);
    catalog_scan(&c);

    CHECK_EQ(read_index("en", 2), 3);
    CHECK(!strcmp(apps[2].version, "1.0.0") && apps[2].size == 328 && apps[2].api == 2);
    hex_is(apps[2].sha256, "d9b67aad8da5388aa5aaec1205cb15bd56eb2e3bf32e6a391a6702f9d64ad3f2");
    CHECK_EQ(apps[2].icon_size, 206);
    listing_compare(apps, 3, &c, 2);
    CHECK(apps[0].state == LINK_APP_NEW && apps[2].state == LINK_APP_NEW && !apps[2].have[0]);

    /* A system of interface 1 runs none of them. */
    CHECK_EQ(read_index("en", 1), 3);
    CHECK(!strcmp(apps[2].version, "1.1.0") && apps[2].size == 132);
    listing_compare(apps, 3, &c, 1);
    CHECK(apps[0].state == LINK_APP_TOO_NEW && apps[2].state == LINK_APP_TOO_NEW);

    /* Installed: older, the same, or one this system cannot run any more. */
    const char *why;
    make(p, "snake", "1.0.0", sizeof p, 1);
    CHECK(catalog_install(&c, p, sizeof p, &why) >= 0);
    make(p, "fish", "2.1.0", sizeof p, 2);
    CHECK(catalog_install(&c, p, sizeof p, &why) >= 0);
    read_index("en", 3);
    listing_compare(apps, 3, &c, 3);
    CHECK(apps[2].state == LINK_APP_UPDATE && !strcmp(apps[2].have, "1.0.0"));
    CHECK(apps[0].state == LINK_APP_INSTALLED && !strcmp(apps[0].have, "2.1.0"));
    CHECK(apps[1].state == LINK_APP_NEW);
    read_index("en", 1);
    listing_compare(apps, 3, &c, 1);
    CHECK(apps[2].state == LINK_APP_INSTALLED && apps[1].state == LINK_APP_TOO_NEW);
}

static void refusing(void)
{
    /* Not a whole index of this format. */
    CHECK_EQ(read_in(index_text, index_size - 2, 100, "en", 3, LINK_APPS_MAX), -1);
    CHECK_EQ(read_changed("", "\"format\": 1", "\"format\": 2"), -1);
    CHECK_EQ(read_changed("", "\"format\": 1,", ""), -1);
    CHECK_EQ(read_in("<html>", 6, 6, "en", 3, LINK_APPS_MAX), -1);
    CHECK_EQ(read_in("", 0, 1, "en", 3, LINK_APPS_MAX), -1);

    /* A broken app is left out, the others stay. */
    CHECK_EQ(read_changed("", "\"id\": \"fish\"", "\"id\": \"Fish\""), 2);
    CHECK_EQ(read_changed("", "\"id\": \"fish\"", "\"id\": \"fish-and-chips-x\""), 2);
    CHECK_EQ(read_changed("", "\"name\": \"Fish\"", "\"name\": \"\""), 2);
    CHECK_EQ(
        read_changed("", "\"name\": \"Fish\"", "\"name\": \"Fish, and the rest of the sea, too\""),
        2);
    CHECK_EQ(read_changed("", "\"summary\": \"All about fish\"", "\"summary\": 5"), 3);
    CHECK_EQ(read_changed("\"fish\"", "\"versions\": [", "\"versions\": [], \"x\": ["), 2);

    /* A broken version is left out: here the one for interface 3, so snake takes the other. */
    static const char *const versions[][2] = {
        {"\"sha256\": \"7872", "\"sha256\": \"0872e"},
        {"\"sha256\": \"7872", "\"sha256\": \"G872"},
        {"\"size\": 132", "\"size\": 0"},
        {"\"size\": 132", "\"size\": 262145"},
        {"\"size\": 132", "\"size\": \"132\""},
        {"\"api\": 3", "\"api\": -3"},
        {"\"version\": \"1.1.0\"", "\"version\": \"1.1.0-beta.12345\""},
        {"\"file\": \"store", "\"file\": \"http://example.com/store"},
        {"\"file\": \"store/snake/1.1.0.app\"", "\"file\": \"\""},
        {"\"file\": \"store/snake/1.1.0.app\",", ""},
    };
    for (size_t i = 0; i < sizeof versions / sizeof *versions; i++) {
        CHECK_EQ(read_changed("\"snake\"", versions[i][0], versions[i][1]), 3);
        CHECK(!strcmp(apps[2].version, "1.0.0"));
    }
    CHECK_EQ(read_changed("\"snake\"", "\"file\": \"store/snake/1.1.0.app\"",
                          "\"file\": \"https://example.com/snake.app\""),
             3);
    CHECK(!strcmp(apps[2].file, "https://example.com/snake.app"));

    /* An icon that is not base64, too large, or not a whole path is none. */
    static const char *const icons[][2] = {
        {"\"QQoUggABAgMA\"", "\"QQoUggABAgM\""},
        {"\"QQoUggABAgMA\"", "\"QQoUgg=BAgMA\""},
        {"\"QQoUggABAgMA\"", "\"QQoUggABAgM=\""},
        {"\"QQoUggABAgMA\"", "5"},
        {"\"QQoUggABAgMA\"", "\"QQoUggABAgMA\", \"QQoUggABAgMA\""},
    };
    for (size_t i = 0; i < sizeof icons / sizeof *icons; i++) {
        CHECK_EQ(read_changed("\"snake\"", icons[i][0], icons[i][1]), 3);
        CHECK_EQ(apps[2].icon_size, 0);
    }
    static char large[1200];
    for (int i = 0; i < 3; i++)
        strcat(large, "\"QQoUvwABAgMEBQYHCAkKCwwNDg8QERITFBUWFxgZGhscHR4fICEiIyQlJicoKSorLC0uLzAx"
                      "MjM0NTY3ODk6Ozw9Pj9AQUJDREVGR0hJSktMTU5PUFFSU1RVVldYWVpbXF1eX2BhYmNkZWZnaGlq"
                      "a2xtbm9wcXJzdHV2d3h5ent8faUAAQIDBAUGBwgJCgsMDQ4PEBESExQVFhcYGRobHB0eHyAhIiMk"
                      "JSYnKCkqKywtLi8wMTIzNDU2Nzg5\", ");
    strcat(large, "\"QQoUggABAgMA\"");
    CHECK_EQ(read_changed("\"snake\"", "\"QQoUggABAgMA\"", large), 3);
    CHECK_EQ(apps[2].icon_size, 0);
}

/* --- Installing --- */

static uint64_t lanes[2];

/* Two lanes of FNV-1a. Pieces of any size give the same digest. */
static void hash(void *context, const void *bytes, size_t size)
{
    (void)context;
    const uint8_t *p = bytes;
    for (size_t k = 0; k < size; k++)
        for (int i = 0; i < 2; i++)
            lanes[i] = (lanes[i] ^ p[k]) * 1099511628211u;
}

static void digest(uint8_t out[32])
{
    for (int i = 0; i < 32; i++)
        out[i] = (uint8_t)(lanes[i / 8 % 2] >> (i % 8 * 8));
}

static void hash_start(void)
{
    lanes[0] = 14695981039346656037u;
    lanes[1] = 0x9e3779b97f4a7c15u;
}

static void digest_of(const uint8_t *p, size_t size, uint8_t out[32])
{
    hash_start();
    hash(NULL, p, size);
    digest(out);
}

static link_app_t offered(const uint8_t *package)
{
    const os_package_t *p = (const os_package_t *)(const void *)package;
    link_app_t a = {.size = p->size, .api = 1};
    strcpy(a.id, p->id);
    strcpy(a.version, p->version);
    digest_of(package, p->size, a.sha256);
    return a;
}

/* Streams the first `send` bytes of `package` in pieces of `piece`, and ends with what the index
 * says in `a`. NULL if it was installed. */
static const char *stream(catalog_t *c, const uint8_t *package, const link_app_t *a, size_t send,
                          size_t piece)
{
    listing_install_t in = {.hash = hash};
    uint32_t need, most;
    if (!listing_install_start(&in, c, a, &need, &most))
        return "no room";
    hash_start();
    for (size_t at = 0; at < send; at += piece)
        if (!listing_install_piece(&in, package + at, send - at < piece ? send - at : piece))
            return in.why;
    uint8_t got[32];
    digest(got);
    const char *why = listing_install_end(&in, a, got);
    if (!why)
        CHECK(catalog_keep(c, in.page) >= 0);
    return why;
}

static bool holds(const catalog_t *c, const char *id, const char *version)
{
    int i = catalog_find(c, id);
    return i >= 0 && !strcmp(catalog_app(c, i)->version, version) && intact(c, i);
}

static void installing(void)
{
    static uint8_t a1[OS_APP_PAGE + 4000], a2[OS_APP_PAGE + 9000], b[30000];
    static catalog_t c = {
        .flash = flash, .pages = PAGES, .erase = flash_erase, .write = flash_write};
    make(a1, "snake", "1.0.0", sizeof a1, 1);
    make(a2, "snake", "1.1.0", sizeof a2, 2);
    make(b, "clock", "2.0.0", sizeof b, 3);
    link_app_t snake1 = offered(a1), snake2 = offered(a2), clock = offered(b);
    memset(flash, 0xff, SIZE);
    catalog_scan(&c);

    /* Pieces as a download gives them, and odd ones. */
    CHECK(!stream(&c, a1, &snake1, sizeof a1, 512));
    CHECK(holds(&c, "snake", "1.0.0"));
    CHECK(!stream(&c, b, &clock, sizeof b, 333));
    CHECK(holds(&c, "clock", "2.0.0"));
    CHECK_EQ(c.count, 2);

    /* Cut short, or not the file the index names: flash has the bytes, but no app. */
    erases = 0;
    CHECK(!strcmp(stream(&c, a2, &snake2, sizeof a2 - 1, 512), "cut short"));
    CHECK_EQ(erases, (sizeof a2 - 1 + CATALOG_SECTOR - 1) / CATALOG_SECTOR); /* None past it. */
    link_app_t wrong = snake2;
    wrong.sha256[31] ^= 1;
    CHECK(!strcmp(stream(&c, a2, &wrong, sizeof a2, 4096), "not the file the index names"));
    wrong = snake2;
    strcpy(wrong.id, "fish");
    CHECK(!strcmp(stream(&c, a2, &wrong, sizeof a2, 4096), "not the app the index names"));
    wrong = snake2;
    strcpy(wrong.version, "1.2.0");
    CHECK(!strcmp(stream(&c, a2, &wrong, sizeof a2, 4096), "not the app the index names"));
    catalog_scan(&c);
    CHECK_EQ(c.count, 2);
    CHECK(holds(&c, "snake", "1.0.0"));

    /* More than the index says. */
    wrong = snake2;
    wrong.size--;
    CHECK(!strcmp(stream(&c, a2, &wrong, sizeof a2, 4096), "larger than it says"));

    /* An update goes to free pages, then the old version goes. */
    CHECK(!stream(&c, a2, &snake2, sizeof a2, 1024));
    CHECK_EQ(c.count, 2);
    CHECK(holds(&c, "snake", "1.1.0"));
    catalog_scan(&c);
    CHECK_EQ(c.count, 2);
    CHECK(holds(&c, "snake", "1.1.0"));

    /* No room: the pages it needs and the most in a row. */
    static uint8_t big[2 * OS_APP_PAGE + 1];
    char id[8];
    for (int i = 0; i < 3; i++) {
        snprintf(id, sizeof id, "big-%d", i);
        make(big, id, "1.0.0", sizeof big, 4);
        link_app_t a = offered(big);
        CHECK(!stream(&c, big, &a, sizeof big, 4096));
    }
    make(big, "last", "1.0.0", sizeof big, 4);
    link_app_t last = offered(big);
    listing_install_t in = {.hash = hash};
    uint32_t need, most;
    CHECK(!listing_install_start(&in, &c, &last, &need, &most));
    CHECK_EQ(need, 3);
    CHECK_EQ(most, 2);

    /* Removed: gone after the next start too, and its pages are free. */
    catalog_forget(&c, catalog_find(&c, "clock"));
    catalog_scan(&c);
    CHECK_EQ(catalog_find(&c, "clock"), -1);
    CHECK(holds(&c, "snake", "1.1.0"));
    CHECK(listing_install_start(&in, &c, &last, &need, &most));
    CHECK_EQ(in.page, 0);
}

/* Cuts the power after every step of an update as it downloads, and starts again each time: one of
 * the two versions is there, whole. */
static void cutting(void)
{
    static uint8_t a1[OS_APP_PAGE + 4000], a2[OS_APP_PAGE + 9000];
    static catalog_t c = {
        .flash = flash, .pages = PAGES, .erase = flash_erase, .write = flash_write};
    make(a1, "snake", "1.0.0", sizeof a1, 1);
    make(a2, "snake", "1.1.0", sizeof a2, 2);
    link_app_t snake1 = offered(a1), snake2 = offered(a2);
    for (long cut = 0;; cut++) {
        power(-1);
        memset(flash, 0xff, SIZE);
        catalog_scan(&c);
        stream(&c, a1, &snake1, sizeof a1, 512);
        power(cut);
        bool done = !stream(&c, a2, &snake2, sizeof a2, 512);
        power(-1);
        catalog_scan(&c);
        bool ok =
            c.count == 1 && (holds(&c, "snake", "1.1.0") || (!done && holds(&c, "snake", "1.0.0")));
        CHECK(ok);
        if (!ok || done)
            break;
    }
}

int main(void)
{
    load();
    reading();
    choosing();
    refusing();
    installing();
    cutting();
    TEST_END();
}
