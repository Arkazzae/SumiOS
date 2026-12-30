#include <stddef.h>
#include <string.h>

#include "data/catalog_alpha3.h"
#include "flash.h"
#include "gfx/path.h"

enum { PAGES = 16, SIZE = PAGES * OS_APP_PAGE };

static catalog_t fresh(void)
{
    catalog_t c = {.flash = flash, .pages = PAGES, .erase = flash_erase, .write = flash_write};
    catalog_scan(&c);
    return c;
}

static uint8_t a1[2 * OS_APP_PAGE], a2[2 * OS_APP_PAGE], b[OS_APP_PAGE];

static const char *check(const uint8_t *p, uint32_t have)
{
    const char *why = catalog_check((const os_package_t *)(const void *)p, 5 * OS_APP_PAGE, have);
    return why ? why : "accepted";
}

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

    /* Every pair of a list from the oldest to the newest, both ways round. Numbers longer than any
     * integer type still count by value. */
    static const char *const order[] = {
        "",
        "0.1.0-alpha",
        "0.1.0-alpha.1",
        "0.1.0-alpha.2",
        "0.1.0-alpha.9",
        "0.1.0-alpha.10",
        "0.1.0-alpha.10.1",
        "0.1.0-alpha.99999999999999999999",
        "0.1.0-alpha.100000000000000000000",
        "0.1.0-beta",
        "0.1.0-beta.1",
        "0.1.0-rc.1",
        "0.1.0-rc.2",
        "0.1.0",
        "0.1.1-alpha.1",
        "0.1.1",
        "0.2.0",
        "1.0.0",
        "18446744073709551615.0.0",
        "18446744073709551616.0.0",
        "99999999999999999999999.0.0",
    };
    enum { N = sizeof order / sizeof *order };
    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++) {
            int c = catalog_compare(order[i], order[j]);
            if ((c > 0) - (c < 0) != (i > j) - (i < j))
                printf("%s against %s: %d\n", order[i], order[j], c);
            CHECK((c > 0) - (c < 0) == (i > j) - (i < j));
        }

    /* Leading zeros and missing parts change nothing, and strange text still ends. */
    CHECK(catalog_compare("01.002.0", "1.2") == 0);
    CHECK(catalog_compare("1.0.0-alpha.01", "1.0.0-alpha.1") == 0);
    CHECK(catalog_compare("1.2.0.1", "1.2.0") > 0);
    CHECK(catalog_compare("v1", "1") < 0);
    CHECK(catalog_compare("1..2", "1.0.2") == 0);
    CHECK(catalog_compare("1.0.0-x", "1.0.0-x") == 0);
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
        const char *got = check(p, sizeof p);
        CHECK(got && !strcmp(got, broken[i].why));
        if (!got || strcmp(got, broken[i].why))
            printf("  case %zu: %s\n", i, got ? got : "accepted");
    }

    /* An icon that runs into the code, a name without its end. */
    make(p, "snake", "1.0.0", 1000, 1);
    p[HEADER_BYTES + 8] = GFX_PATH_LINE << 6 | 30;
    CHECK(!strcmp(check(p, sizeof p), "a broken icon"));
    make(p, "snake", "1.0.0", 1000, 1);
    memset(p + offsetof(os_package_t, name), 'x', 32);
    CHECK(!strcmp(check(p, sizeof p), "a broken name"));

    /* Names: a code that is not two letters, a name that is empty or too long, no end. */
    static const struct {
        char bytes[40];
        size_t size;
    } names[] = {
        {"p\0Nazwa\0\0", 10}, {"PL\0Nazwa\0\0", 11},
        {"pl\0\0\0", 5},      {"pl\0Nazwa-nazwa-nazwa-nazwa-nazwa-na\0\0", 38},
        {"pl\0Nazwa\0", 9},
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        make(p, "snake", "1.0.0", 1000, 1);
        memset(p + HEADER_BYTES + 9, 'x', 160 - HEADER_BYTES - 9);
        memcpy(p + HEADER_BYTES + 9, names[i].bytes, names[i].size);
        CHECK(!strcmp(check(p, sizeof p), "a broken name"));
    }

    /* The icon and the names have to lie in what can be read. */
    make(p, "snake", "1.0.0", 1000, 1);
    CHECK(!strcmp(check(p, HEADER_BYTES + 27), "accepted"));
    CHECK(!strcmp(check(p, HEADER_BYTES + 26), "a broken name"));
    CHECK(!strcmp(check(p, HEADER_BYTES + 8), "a broken icon"));
    CHECK(!strcmp(check(p, HEADER_BYTES - 1), "larger than its room"));
    CHECK(!strcmp(check(p, CATALOG_HEADER_MIN - 1), "not an app"));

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
    static const uint8_t starts[] = {0, 0, 0xff, 'C', 2, 0, 0};
    for (int page = 0; page < 7; page++)
        CHECK_EQ(flash[page * OS_APP_PAGE], starts[page]);

    /* An app that would run past the end of the partition is none. */
    memcpy(flash + 15 * OS_APP_PAGE, a1, HEADER_BYTES);
    c = fresh();
    CHECK_EQ(c.count, 1);
}

/* A package from before the header grew, and the names of a newer one. */
static void older(void)
{
    static uint8_t p[1000];
    const char *why;
    make(p, "level", "1.0.0", sizeof p, 4);
    os_package_t *head = (os_package_t *)(void *)p;
    const os_package_t *found = head;
    const char *names = (const char *)p + os_package_names(found);
    CHECK_EQ(os_package_group(found), OS_GROUP_GAMES);
    CHECK(!strcmp(catalog_name_in(names, "pl"), "Nazwa"));
    CHECK(!strcmp(catalog_name_in(names, "de"), "Name"));
    CHECK(!catalog_name_in(names, "fr"));
    CHECK(!catalog_name_in(names, "p"));
    CHECK(!strcmp(catalog_name(found, "pl"), "Nazwa"));
    CHECK(catalog_name(found, "fr") == found->name);
    CHECK_EQ(catalog_names_size(found), 18);
    CHECK_EQ(catalog_icon_size(found), 9);

    head->header = CATALOG_HEADER_MIN;
    head->icon = CATALOG_HEADER_MIN;
    memmove(p + CATALOG_HEADER_MIN, p + HEADER_BYTES, 9);
    head->crc = catalog_crc(0, p + 16, sizeof p - 16);
    CHECK(!strcmp(check(p, sizeof p), "accepted"));
    CHECK_EQ(os_package_group(found), OS_GROUP_NONE);
    CHECK_EQ(os_package_names(found), 0);
    CHECK_EQ(catalog_names_size(found), 0);
    CHECK(catalog_name(found, "pl") == found->name);

    memset(flash, 0xff, SIZE);
    catalog_t c = fresh();
    CHECK_EQ(install(&c, p, &why), 0);
    c = fresh();
    CHECK_EQ(c.count, 1);
}

/* An app that holds another package at the start of its second page. Once it is taken away, the
 * other one is not found either. */
static void inside(void)
{
    static uint8_t p[OS_APP_PAGE + 30000];
    const char *why;
    memset(flash, 0xff, SIZE);
    make(p, "carrier", "1.0.0", sizeof p, 5);
    memcpy(p + OS_APP_PAGE, b, 30000);
    ((os_package_t *)(void *)p)->crc = catalog_crc(0, p + 16, sizeof p - 16);
    catalog_t c = fresh();
    CHECK_EQ(install(&c, p, &why), 0);
    c = fresh();
    CHECK_EQ(c.count, 1);
    make(p, "carrier", "1.1.0", 1000, 5);
    CHECK(install(&c, p, &why) >= 0);
    c = fresh();
    CHECK_EQ(c.count, 1);
    CHECK_EQ(catalog_find(&c, "clock"), -1);
}

/* Whoever sends a package chooses its bytes. A page of it that looks like a newer clock is not
 * taken for one, wherever the writing stops, so the clock that is there stays. */
static void hostile(void)
{
    static uint8_t p[2 * OS_APP_PAGE + 1000];
    const char *why;
    make(p, "carrier", "1.0.0", sizeof p, 5);
    for (int page = 1; page < 3; page++)
        make(p + page * OS_APP_PAGE, "clock", "9.0.0", 1000, 6);
    seal(p);
    static const uint32_t pieces[] = {1, 1000, 2048, 5000};
    for (size_t i = 0; i < sizeof pieces / sizeof *pieces; i++) {
        memset(flash, 0xff, SIZE);
        catalog_t c = fresh();
        CHECK_EQ(install(&c, b, &why), 0);
        catalog_writer_t w;
        catalog_write_start(&w, 1, sizeof p);
        for (uint32_t done = 0; done < sizeof p;) {
            uint32_t n = sizeof p - done < pieces[i] ? (uint32_t)sizeof p - done : pieces[i];
            CHECK(!catalog_write(&c, &w, p + done, n));
            done += n;
            /* A scan costs, so where it matters: around the start of each page and at the end. */
            if (done % OS_APP_PAGE > 2 * pieces[i] + 8 && done < sizeof p)
                continue;
            catalog_t seen = fresh();
            CHECK_EQ(seen.count, 1);
            CHECK(!strcmp(catalog_app(&seen, 0)->version, "2.0.0"));
        }
        CHECK(!catalog_write_end(&c, &w));
        CHECK(!memcmp(flash + OS_APP_PAGE, p, sizeof p));
        CHECK(catalog_write(&c, &w, p, 1) != NULL);
    }
    catalog_writer_t w;
    catalog_t c = fresh();
    catalog_write_start(&w, 1, CATALOG_PAGES_MAX * OS_APP_PAGE + 1);
    CHECK(catalog_write(&c, &w, p, 1) != NULL);
}

/* Cuts the power after every step of updating an app, and starts again each time. */
static void cutting(void)
{
    const char *why;
    long total = 0;
    for (long cut = 0;; cut++) {
        power(-1);
        memset(flash, 0xff, SIZE);
        catalog_t c = fresh();
        install(&c, b, &why);
        install(&c, a1, &why);
        power(cut);
        bool done = install(&c, a2, &why) >= 0;
        long used = steps;
        power(-1);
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
            total = used;
            break;
        }
    }
    CHECK(total > 100);
}

/* Whatever points into a package hears of it before its pages change, and only then. */
static char gone[8][16];
static int gone_count;

static void going(const os_package_t *p)
{
    if (gone_count < 8)
        memcpy(gone[gone_count], p->id, 16);
    gone_count++;
}

static void told(void)
{
    const char *why;
    memset(flash, 0xff, SIZE);
    catalog_t c = fresh();
    c.going = going;
    CHECK_EQ(install(&c, a1, &why), 0);
    CHECK_EQ(install(&c, b, &why), 1);
    CHECK_EQ(gone_count, 0);
    CHECK_EQ(install(&c, a1, &why), 0); /* The same package: nothing changes. */
    CHECK_EQ(gone_count, 0);

    /* An update goes to free pages, then the old snake goes, once. */
    CHECK(install(&c, a2, &why) >= 0);
    CHECK_EQ(gone_count, 1);
    CHECK(!strcmp(gone[0], "snake"));

    /* Taken away: told before the first word goes. */
    gone_count = 0;
    catalog_forget(&c, catalog_find(&c, "clock"));
    CHECK_EQ(gone_count, 1);
    CHECK(!strcmp(gone[0], "clock"));
    gone_count = 0;
    CHECK_EQ(c.count, 1);
    catalog_forget(&c, 0);
    CHECK_EQ(gone_count, 1);
    CHECK(!strcmp(gone[0], "snake"));
}

/* A package with a cover at `cover`, its constants and code after it. */
static void with_cover(uint8_t *p, uint32_t cover)
{
    enum { CODE = 160 + OS_COVER_BYTES };
    make(p, "fishing", "1.1.0", CODE + 1000, 1);
    os_package_t *h = (os_package_t *)(void *)p;
    h->code = CODE;
    h->cover = cover;
    seal(p);
}

/* The cover lies between the header and the code, beyond the 4 KB that the shelf reads, and the
 * check of 0.1.0-alpha.3 takes such a package as it takes any other. */
static void covers(void)
{
    static uint8_t p[2 * OS_APP_PAGE];
    uint32_t have = HEADER_BYTES + 27, code = 160 + OS_COVER_BYTES;
    with_cover(p, 160);
    const os_package_t *h = (const os_package_t *)(const void *)p;
    CHECK_EQ(os_package_cover(h), 160);
    CHECK(!strcmp(check(p, have), "accepted"));
    CHECK(!strcmp(check(p, h->size), "accepted"));
    CHECK(!alpha3_check(h, 5 * OS_APP_PAGE, have));
    CHECK(!alpha3_check(h, 5 * OS_APP_PAGE, CATALOG_SECTOR));

    const uint32_t broken[] = {4, HEADER_BYTES - 4, 162, 164, code, code + 4};
    for (size_t i = 0; i < sizeof broken / sizeof *broken; i++) {
        with_cover(p, broken[i]);
        CHECK(!strcmp(check(p, h->size), "a broken cover"));
    }
    with_cover(p, code - OS_COVER_BYTES);
    CHECK(!strcmp(check(p, h->size), "accepted"));

    /* An older header ends before the cover, whatever lies there. */
    with_cover(p, 1);
    os_package_t *older = (os_package_t *)(void *)p;
    older->header = offsetof(os_package_t, cover);
    seal(p);
    CHECK_EQ(os_package_cover(older), 0);
    CHECK_EQ(os_package_network(older), 0);
    CHECK(!strcmp(check(p, have), "accepted"));
}

/* The endings a package opens. Broken ones count as none, and the package is still an app. */
static void endings(void)
{
    static uint8_t p[1000];
    const os_package_t *h = (const os_package_t *)(const void *)p;
    static const char good[] = "epub\0txt\0", most[] = "a\0b\0c\0d\0e\0f\0g\0007z\0";
    make_opener(p, "reader", "1.0.0", sizeof p, 4, good, sizeof good);
    CHECK(!strcmp(check(p, CATALOG_SECTOR), "accepted"));
    CHECK_EQ(os_package_network(h), 0);
    CHECK_EQ(catalog_names_size(h), 18);
    CHECK(catalog_opens(h, CATALOG_SECTOR) && !memcmp(catalog_opens(h, CATALOG_SECTOR), good, 10));
    CHECK(catalog_opens(h, h->opens + 10));
    CHECK(!catalog_opens(h, h->opens + 9)); /* Past what was read. */
    CHECK_EQ(catalog_opens_size(good, sizeof good), 10);
    CHECK_EQ(catalog_opens_size(most, sizeof most), 18);

    static const struct {
        const char *bytes;
        uint32_t size;
    } bad[] = {{"", 1},         {"EPUB\0", 6}, {"epub2\0", 7}, {"t.t\0", 5},
               {"txt", 4},      {"\xc5\x82\0", 4}, {"a b\0", 5},
               {"a\0b\0c\0d\0e\0f\0g\0h\0i\0", 19}};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        make_opener(p, "reader", "1.0.0", sizeof p, 4, bad[i].bytes, bad[i].size);
        CHECK(!catalog_opens(h, CATALOG_SECTOR));
        CHECK(!strcmp(check(p, CATALOG_SECTOR), "accepted"));
    }
    os_package_t *change = (os_package_t *)(void *)p;
    const uint32_t outside[] = {offsetof(os_package_t, id), 4, sizeof *h - 1, 264, 100000, 0xffffffff};
    for (size_t i = 0; i < sizeof outside / sizeof *outside; i++) {
        make_opener(p, "abc", "1.0.0", sizeof p, 4, good, sizeof good);
        change->opens = outside[i];
        CHECK(!catalog_opens(h, CATALOG_SECTOR));
    }
    /* An older header ends before the field, whatever lies there. */
    make(p, "reader", "1.0.0", sizeof p, 4);
    CHECK(!catalog_opens(h, CATALOG_SECTOR));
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
    older();
    inside();
    hostile();
    cutting();
    told();
    covers();
    endings();
    TEST_END();
}
