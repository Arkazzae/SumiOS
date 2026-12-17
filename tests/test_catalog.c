#include <stddef.h>
#include <string.h>

#include "gfx/path.h"
#include "system/catalog.h"
#include "test.h"

/* A partition of 16 pages in memory. Like the real flash it is erased in sectors of 4 KB and
 * written in steps of 256 bytes. Once `budget` steps are used up, the power is gone: nothing more
 * is changed, and the step that was going on is half done. */
enum { PAGES = 16, SECTOR = 4096, STEP = 256, SIZE = PAGES * OS_APP_PAGE };

static _Alignas(16) uint8_t flash[SIZE];
static long budget = -1, steps;
static bool dead;

/* False once the power is gone. The step that it ends is done in part, nothing after it. */
static bool spend(void)
{
    steps++;
    if (budget < 0)
        return true;
    if (budget > 0) {
        budget--;
        return true;
    }
    return false;
}

static bool erase(uint32_t page, uint32_t count)
{
    for (uint32_t at = page * OS_APP_PAGE; at < (page + count) * OS_APP_PAGE; at += SECTOR) {
        bool on = spend();
        if (!dead)
            memset(flash + at, 0xff, on ? SECTOR : SECTOR / 2);
        if (!on) {
            dead = true;
            return false;
        }
    }
    return true;
}

static bool write(uint32_t at, const void *data, uint32_t size)
{
    const uint8_t *p = data;
    for (uint32_t i = 0; i < size; i += STEP) {
        bool on = spend();
        uint32_t n = size - i < STEP ? size - i : STEP;
        n = dead ? 0 : on ? n : n / 2;
        for (uint32_t k = 0; k < n; k++)
            flash[at + i + k] &= p[i + k]; /* Writing only clears bits. */
        if (!on) {
            dead = true;
            return false;
        }
    }
    return true;
}

static catalog_t fresh(void)
{
    catalog_t c = {.flash = flash, .pages = PAGES, .erase = erase, .write = write};
    catalog_scan(&c);
    return c;
}

/* A package with a 9-byte icon, constants and code, `size` bytes in all. */
static uint32_t make(uint8_t *out, const char *id, const char *version, uint32_t size, uint8_t fill)
{
    static const uint8_t icon[] = {
        GFX_PATH_MOVE << 6 | 1, 10, 10, GFX_PATH_LINE << 6 | 2, 200, 10, 100, 200, GFX_PATH_END};
    os_package_t p = {
        .magic = OS_PACKAGE_MAGIC,
        .format = OS_PACKAGE_FORMAT,
        .header = sizeof p,
        .size = size,
        .api = 1,
        .needs = 3,
        .app = OS_APP_DATA + 112,
        .icon = sizeof p,
        .code = 160,
        .code_end = size,
    };
    strcpy(p.id, id);
    strcpy(p.name, "Name");
    strcpy(p.version, version);
    memset(out, fill, size);
    memcpy(out, &p, sizeof p);
    memcpy(out + sizeof p, icon, sizeof icon);
    p.crc = catalog_crc(0, out + 16, size - 16);
    memcpy(out + offsetof(os_package_t, crc), &p.crc, 4);
    return size;
}

static bool intact(const catalog_t *c, int i)
{
    const os_package_t *p = catalog_app(c, i);
    return !catalog_check(p, CATALOG_PAGES_MAX * OS_APP_PAGE) &&
           catalog_crc(0, (const uint8_t *)p + 16, p->size - 16) == p->crc;
}

static uint8_t a1[2 * OS_APP_PAGE], a2[2 * OS_APP_PAGE], b[OS_APP_PAGE];

static int install(catalog_t *c, const uint8_t *package, const char **why)
{
    return catalog_install(c, package, ((const os_package_t *)(const void *)package)->size, why);
}

static void versions(void)
{
    CHECK(catalog_compare("1.2.0", "1.2.0") == 0);
    CHECK(catalog_compare("1.10.0", "1.9.2") > 0);
    CHECK(catalog_compare("1.9.2", "1.10.0") < 0);
    CHECK(catalog_compare("2.0.0", "10.0.0") < 0);
    CHECK(catalog_compare("1.2.0-beta.1", "1.2.0") < 0);
    CHECK(catalog_compare("1.2.0", "1.2.0-rc.1") > 0);
    CHECK(catalog_compare("1.2.0-beta.1", "1.2.0-rc.1") < 0);
    CHECK(catalog_compare("1.2", "1.2.0") == 0);
}

static void installing(void)
{
    const char *why;
    memset(flash, 0xff, SIZE);
    catalog_t c = fresh();
    CHECK_EQ(c.count, 0);

    CHECK_EQ(install(&c, a1, &why), 0);
    CHECK_EQ(install(&c, b, &why), 1);
    CHECK_EQ(c.first[0], 0);
    CHECK_EQ(c.first[1], 2);
    CHECK(!strcmp(catalog_app(&c, 0)->id, "snake"));

    /* The same package again changes nothing. */
    steps = 0;
    CHECK_EQ(install(&c, a1, &why), 0);
    CHECK_EQ(steps, 0);

    /* A newer version goes to free pages, then the old one goes. */
    int i = install(&c, a2, &why);
    CHECK(i >= 0);
    CHECK_EQ(c.count, 2);
    CHECK(!strcmp(catalog_app(&c, i)->version, "1.1.0"));
    CHECK_EQ(c.first[i], 3);
    c = fresh();
    CHECK_EQ(c.count, 2);
    CHECK_EQ(catalog_find(&c, "snake"), 1);
    CHECK_EQ(catalog_find(&c, "clock"), 0);
    CHECK_EQ(catalog_find(&c, "notes"), -1);

    /* The old version fits its place again. */
    CHECK_EQ(c.first[install(&c, a1, &why)], 0);
}

static void refusing(void)
{
    static uint8_t p[5 * OS_APP_PAGE];
    const char *why;
    memset(flash, 0xff, SIZE);
    catalog_t c = fresh();

    make(p, "snake", "1.0.0", 1000, 1);
    p[500] ^= 1;
    CHECK_EQ(install(&c, p, &why), -1);
    CHECK(!strcmp(why, "damaged"));
    CHECK_EQ(catalog_install(&c, p, 999, &why), -1);
    CHECK(!strcmp(why, "larger than its room"));

    make(p, "snake", "1.0.0", 1000, 1);
    CHECK_EQ(catalog_install(&c, p, 1001, &why), -1);
    CHECK(!strcmp(why, "not the size it says"));

    struct {
        size_t at, bytes;
        uint32_t value;
        const char *why;
    } broken[] = {
        {offsetof(os_package_t, magic), 4, 0, "not an app"},
        {offsetof(os_package_t, format), 2, 2, "a package format this system does not know"},
        {offsetof(os_package_t, header), 2, 64, "larger than its room"},
        {offsetof(os_package_t, size), 4, 5 * OS_APP_PAGE, "larger than its room"},
        {offsetof(os_package_t, code), 4, 162, "code outside the package"},
        {offsetof(os_package_t, code_end), 4, 1004, "code outside the package"},
        {offsetof(os_package_t, app), 4, OS_APP_DATA + 140,
         "the app's table is not among its constants"},
        {offsetof(os_package_t, app), 4, OS_APP_DATA + 113,
         "the app's table is not among its constants"},
        {offsetof(os_package_t, app), 4, 0x3C000000, "the app's table is not among its constants"},
        {offsetof(os_package_t, icon), 4, 150, "a broken icon"},
        {offsetof(os_package_t, icon), 4, 50, "a broken icon"},
        {offsetof(os_package_t, id), 1, 'A', "a broken name"},
        {offsetof(os_package_t, id), 1, 0, "a broken name"},
    };
    for (size_t i = 0; i < sizeof broken / sizeof *broken; i++) {
        make(p, "snake", "1.0.0", 1000, 1);
        memcpy(p + broken[i].at, &broken[i].value, broken[i].bytes);
        const char *got = catalog_check((const os_package_t *)(const void *)p, sizeof p);
        CHECK(got && !strcmp(got, broken[i].why));
        if (!got || strcmp(got, broken[i].why))
            printf("  case %zu: %s\n", i, got ? got : "accepted");
    }

    /* An icon that runs into the code, a name without its end. */
    make(p, "snake", "1.0.0", 1000, 1);
    p[sizeof(os_package_t) + 8] = GFX_PATH_LINE << 6 | 30;
    CHECK(!strcmp(catalog_check((const os_package_t *)(const void *)p, sizeof p), "a broken icon"));
    make(p, "snake", "1.0.0", 1000, 1);
    memset(p + offsetof(os_package_t, name), 'x', 32);
    CHECK(!strcmp(catalog_check((const os_package_t *)(const void *)p, sizeof p), "a broken name"));

    /* Five pages are more than an app may have. */
    make(p, "snake", "1.0.0", 5 * OS_APP_PAGE, 1);
    CHECK_EQ(catalog_install(&c, p, 5 * OS_APP_PAGE, &why), -1);

    /* Full. */
    char id[8];
    for (int i = 0; i < 4; i++) {
        snprintf(id, sizeof id, "app-%d", i);
        make(p, id, "1.0.0", 3 * OS_APP_PAGE + 1, 1);
        CHECK_EQ(install(&c, p, &why), i);
    }
    make(p, "last", "1.0.0", 1000, 1);
    CHECK_EQ(install(&c, p, &why), -1);
    CHECK(!strcmp(why, "no room for it"));
}

static void finding(void)
{
    memset(flash, 0xff, SIZE);
    /* Three copies of one app, the oldest damaged, and one app in the last page. Only installing
     * checks the checksum, so the damage is not noticed here. */
    memcpy(flash, a1, sizeof a1);
    memset(flash + 1000, 0, 4);
    memcpy(flash + 3 * OS_APP_PAGE, a2, sizeof a2);
    memcpy(flash + 5 * OS_APP_PAGE, a1, sizeof a1);
    memcpy(flash + 15 * OS_APP_PAGE, b, sizeof b);
    catalog_t c = fresh();
    CHECK_EQ(c.count, 2);
    CHECK_EQ(c.first[0], 3);
    CHECK_EQ(c.first[1], 15);
    CHECK_EQ(flash[0], 0xff);
    CHECK_EQ(flash[5 * OS_APP_PAGE], 0xff);

    /* An app that would run past the end of the partition is none. */
    memcpy(flash + 15 * OS_APP_PAGE, a1, sizeof(os_package_t));
    c = fresh();
    CHECK_EQ(c.count, 1);
}

/* Cuts the power after every step of updating an app, and starts again each time. */
static void cutting(void)
{
    const char *why;
    long total = 0;
    for (long cut = 0;; cut++) {
        budget = -1;
        memset(flash, 0xff, SIZE);
        catalog_t c = fresh();
        install(&c, b, &why);
        install(&c, a1, &why);
        budget = cut;
        dead = false;
        steps = 0;
        bool done = install(&c, a2, &why) >= 0;
        budget = -1;
        dead = false;
        c = fresh();
        int snake = catalog_find(&c, "snake");
        bool ok = c.count == 2 && snake >= 0 && intact(&c, snake) &&
                  intact(&c, catalog_find(&c, "clock"));
        const char *version = snake >= 0 ? catalog_app(&c, snake)->version : "";
        ok = ok && (done ? !strcmp(version, "1.1.0") : true);
        CHECK(ok);
        if (!ok) {
            printf("  cut after %ld steps: %d apps, snake %s\n", cut, c.count, version);
            break;
        }
        if (done) {
            total = steps;
            break;
        }
    }
    CHECK(total > 100);
}

int main(void)
{
    make(a1, "snake", "1.0.0", OS_APP_PAGE + 4000, 1);
    make(a2, "snake", "1.1.0", OS_APP_PAGE + 9000, 2);
    make(b, "clock", "2.0.0", 30000, 3);
    versions();
    installing();
    refusing();
    finding();
    cutting();
    TEST_END();
}
