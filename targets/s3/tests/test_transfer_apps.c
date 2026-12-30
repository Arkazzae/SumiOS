/* The install of a package from USB (transfer_apps.c) with the real library,
 * the owner's list and the settings store. Whatever fails and wherever the
 * power goes, a build starts only with the owner's word, and no word is left
 * for a build that is not there. */
#include "gfx/assets.h"
#include "gfx/text.h"
#include "transfer_library.h"
#include "test.h"
#include "text/text.h"

enum { SMALL = 9000 };
static uint8_t old[SMALL], next[SMALL], other[SMALL], work[S3_APPS_WORK];

static void seal(uint8_t *out)
{
    os_package_t *p = (os_package_t *)(void *)out;
    p->crc = catalog_crc(0, out + 16, SMALL - 16);
}

static void make(uint8_t *out, const char *id, uint8_t fill)
{
    os_package_t p = {
        .magic = OS_PACKAGE_MAGIC, .format = OS_PACKAGE_FORMAT, .header = sizeof p, .size = SMALL,
        .api = SUMIOS_API, .needs = 3, .app = OS_APP_DATA + 160, .code = 192, .code_end = SMALL,
    };
    strcpy(p.id, id);
    strcpy(p.name, "Name");
    strcpy(p.version, "1.0.0");
    memset(out, fill, SMALL);
    memcpy(out, &p, sizeof p);
    seal(out);
}

static const uint8_t *sha(const uint8_t *data)
{
    static uint8_t out[4][32];
    static unsigned turn;
    uint8_t *to = out[turn++ % 4];
    s3_sha256_t h;
    s3_sha256_begin(&h);
    s3_sha256_add(&h, data, SMALL);
    s3_sha256_end(&h, to);
    return to;
}

static bool allowed(const uint8_t *data)
{
    return permit_has(sha(data));
}

/* As the owner's Enter. The package waits in the app page. */
static s3_apps_open_t install(const uint8_t *data)
{
    memcpy(app_page, data, SMALL);
    return s3_transfer_install(((const os_package_t *)(const void *)data)->id, app_page, SMALL, sha(data));
}

static bool holds(const uint8_t *data)
{
    const os_package_t *p = s3_install_flash(((const os_package_t *)(const void *)data)->id);
    return p && !memcmp(p, data, SMALL);
}

/* What the launcher gets, and which build it is about. */
static s3_apps_open_t opens(const char *id, const uint8_t **which)
{
    const os_app_t *app;
    const os_package_t *package;
    int k = s3_apps_find(id);
    *which = NULL;
    if (k < 0)
        return S3_APPS_GONE;
    s3_apps_open_t why = s3_apps_open(k, work, &app, &package);
    const s3_apps_question_t *q = (const s3_apps_question_t *)(const void *)work;
    if (why == S3_APPS_READY)
        *which = !memcmp(package, old, SMALL) ? old : !memcmp(package, next, SMALL) ? next : NULL;
    else if (why == S3_APPS_ASKS)
        *which = !memcmp(q->sha256, sha(old), 32) ? old : !memcmp(q->sha256, sha(next), 32) ? next : NULL;
    return why;
}

static bool starts(const uint8_t *data)
{
    const uint8_t *which;
    return opens(((const os_package_t *)(const void *)data)->id, &which) == S3_APPS_READY && which == data;
}

/* An empty device with the switch on. */
static void fresh(void)
{
    blank();
    memset(&official, 0, sizeof official);
    CHECK(permit_switch(true) && s3_store_flush());
    changes = 0;
}

static void name_official(const uint8_t *data)
{
    strcpy(official.id, ((const os_package_t *)(const void *)data)->id);
    official.size = SMALL;
    memcpy(official.sha256, sha(data), 32);
}

/* The list as it is, to compare. */
typedef struct {
    uint8_t bytes[1024];
    size_t size;
} kept_t;

static kept_t keep(void)
{
    kept_t k = {{0}, 0};
    k.size = s3_app_load(S3_SYSTEM_ID, S3_PERMIT_KEY, k.bytes, sizeof k.bytes);
    return k;
}

static bool same(const kept_t *a)
{
    kept_t b = keep();
    return a->size == b.size && !memcmp(a->bytes, b.bytes, sizeof b.bytes);
}

/* Nothing is written and nothing is allowed for what is no such package. */
static void refused(void)
{
    fresh();
    kept_t before = keep();
    static uint8_t bad[SMALL];
    os_package_t *p = (os_package_t *)(void *)app_page;
    for (int allow = 0; allow < 2; ++allow) {
        const uint8_t *word = allow ? sha(next) : NULL;
        /* Even an official one that says another id than the screen did. */
        name_official(next);
        memcpy(app_page, next, SMALL);
        CHECK_EQ(s3_transfer_install("other", app_page, SMALL, word), S3_APPS_GONE);
        CHECK_EQ(s3_transfer_install("app", app_page, SMALL - 4, word), S3_APPS_GONE);
        CHECK_EQ(s3_transfer_install("app", app_page, SMALL + 4, word), S3_APPS_GONE);
        CHECK_EQ(s3_transfer_install("app", app_page, 8, word), S3_APPS_GONE);
        app_page[SMALL - 1] ^= 1;
        CHECK_EQ(s3_transfer_install("app", app_page, SMALL, word), S3_APPS_GONE);
        memcpy(app_page, next, SMALL);
        app_page[0] ^= 1;
        CHECK_EQ(s3_transfer_install("app", app_page, SMALL, word), S3_APPS_GONE);
        for (int i = 0; i < 3; ++i) {
            memcpy(app_page, next, SMALL);
            if (i == 2)
                p->needs = FUNCTIONS + 1;
            else
                p->api += i ? 1 : -1;
            seal(app_page);
            memcpy(bad, app_page, SMALL);
            CHECK_EQ(s3_transfer_install("app", app_page, SMALL, allow ? sha(bad) : NULL),
                     i ? S3_APPS_TOO_NEW : S3_APPS_TOO_OLD);
        }
    }
    /* Without the owner's word it is up to the list. */
    memset(&official, 0, sizeof official);
    memcpy(app_page, next, SMALL);
    CHECK_EQ(s3_transfer_install("app", app_page, SMALL, NULL), S3_APPS_ASKS);
    /* A word about other bytes than these. */
    CHECK_EQ(s3_transfer_install("app", app_page, SMALL, sha(old)), S3_APPS_ASKS);
    CHECK(!changes && same(&before));
    CHECK(permit_switch(false));
    CHECK_EQ(install(next), S3_APPS_OFF);
    CHECK(!changes && !permit_has(NULL));
}

static bool listed_first;

static void look_at_list(void)
{
    listed_first = allowed(next) && !allowed(old);
}

static void installs(void)
{
    /* The screen's verdicts. */
    fresh();
    name_official(other);
    CHECK_EQ(s3_transfer_says("other", SMALL, sha(other)), S3_APPS_READY);
    CHECK_EQ(s3_transfer_says("app", SMALL, sha(next)), S3_APPS_ASKS);
    CHECK_EQ(s3_transfer_says("mail", SMALL, sha(next)), S3_APPS_RESERVED);
    CHECK(permit_add(sha(next), NULL));
    CHECK_EQ(s3_transfer_says("app", SMALL, sha(next)), S3_APPS_READY);
    CHECK(permit_switch(false));
    CHECK_EQ(s3_transfer_says("app", SMALL, sha(next)), S3_APPS_OFF);
    CHECK_EQ(s3_transfer_says("other", SMALL, sha(other)), S3_APPS_READY);
    /* Other bytes under an official id, a reserved one too. */
    CHECK_EQ(s3_transfer_says("other", SMALL, sha(old)), S3_APPS_UNLISTED);
    CHECK(permit_switch(true));
    CHECK_EQ(s3_transfer_says("other", SMALL, sha(old)), S3_APPS_ASKS);
    strcpy(official.id, "mail");
    CHECK_EQ(s3_transfer_says("mail", SMALL, sha(old)), S3_APPS_UNLISTED);

    /* The first build, then another in its place. The list has the new one
     * before flash has a byte of it. */
    fresh();
    CHECK_EQ(install(old), S3_APPS_READY);
    CHECK(allowed(old) && holds(old) && starts(old));
    changes = 0;
    on_change = look_at_list;
    CHECK_EQ(install(next), S3_APPS_READY);
    on_change = NULL;
    CHECK(listed_first);
    CHECK(allowed(next) && !allowed(old) && holds(next) && starts(next));
    CHECK(!s3_apps_genuine(s3_install_flash("app")));
    CHECK(s3_store_flush());
    start();
    CHECK(allowed(next) && starts(next));

    /* A build that is there already, but is not on the list. */
    CHECK(permit_drop(sha(next)));
    changes = 0;
    CHECK_EQ(install(next), S3_APPS_READY);
    CHECK(!changes && allowed(next) && starts(next));

    /* In place of the official one, and back. */
    fresh();
    name_official(old);
    memcpy(app_page, old, SMALL);
    CHECK_EQ(s3_transfer_install("app", app_page, SMALL, NULL), S3_APPS_READY);
    CHECK(!permit_has(NULL) && starts(old));
    CHECK_EQ(install(next), S3_APPS_READY);
    CHECK(allowed(next) && starts(next));
    memcpy(app_page, old, SMALL);
    CHECK_EQ(s3_transfer_install("app", app_page, SMALL, NULL), S3_APPS_READY);
    CHECK(!allowed(old) && starts(old));
}

/* A list of `n` other builds, oldest first. */
static void fill(unsigned n)
{
    uint8_t d[32];
    while (n) {
        memset(d, (int)n--, sizeof d);
        CHECK(permit_add(d, NULL));
    }
}

static unsigned listed_builds(void)
{
    unsigned n = 0;
    uint8_t d[32];
    while (permit_at(n, d))
        ++n;
    return n;
}

static void no_room(void)
{
    static uint8_t third[SMALL];
    make(third, "third", 7);
    /* What was allowed before is allowed after, also with a full list. */
    for (int full = 0; full < 2; ++full) {
        fresh();
        CHECK_EQ(install(other), S3_APPS_READY);
        CHECK_EQ(install(old), S3_APPS_READY);
        if (full)
            fill(PERMIT_MAX - 2);
        unsigned n = listed_builds();
        CHECK_EQ(n, full ? PERMIT_MAX : 2);
        changes = 0;
        CHECK_EQ(install(next), S3_APPS_FULL);
        CHECK_EQ(install(third), S3_APPS_FULL);
        CHECK(!changes && listed_builds() == n);
        CHECK(allowed(old) && allowed(other) && !allowed(next) && !allowed(third));
        CHECK(starts(old));
        /* The build in flash is not on the list. */
        CHECK(permit_drop(sha(old)));
        CHECK_EQ(install(next), S3_APPS_FULL);
        CHECK(!allowed(old) && !allowed(next) && allowed(other) && listed_builds() == n - 1);
    }
}

/* The settings store has no room for the owner's word. */
static void no_word(void)
{
    static const uint8_t junk[1024] = {1};
    fresh();
    char name[] = "a";
    for (; s3_app_save("filler", name, junk, sizeof junk); ++name[0]) {
    }
    size_t left = s3_store_free();
    CHECK(left > 34 && left < sizeof junk + 34);
    CHECK(s3_app_save("filler", name, junk, left - 34));
    kept_t before = keep();
    changes = 0;
    CHECK_EQ(install(next), S3_APPS_FULL);
    CHECK(!changes && same(&before) && !permit_has(NULL) && !s3_install_flash("app"));
}

/* After a failure at some step. */
static void after(bool there)
{
    const uint8_t *which;
    s3_apps_open_t why = opens("app", &which);
    CHECK(!allowed(next));
    CHECK(allowed(old) == there);
    if (there)
        CHECK((why == S3_APPS_READY && which == old) || (why == S3_APPS_ASKS && which == next));
    else
        CHECK(why == S3_APPS_GONE || (why == S3_APPS_ASKS && which == next));
}

/* Flash that stops at each change in turn: the power goes, one change fails,
 * or all from there on. With and without a build before. */
static void broken_flash(void)
{
    enum { CUT, ONCE, FOR_GOOD, WAYS };
    unsigned kept = 0, asked = 0;
    for (int there = 0; there < 2; ++there)
        for (int way = 0; way < WAYS; ++way) {
            bool whole = false;
            for (long at = 1; !whole; ++at) {
                CHECK(at < 1000);
                fresh();
                if (there)
                    CHECK_EQ(install(old), S3_APPS_READY);
                CHECK(s3_store_flush());
                power = at;
                power_back = way == ONCE;
                s3_apps_open_t why = install(next);
                whole = power > 0; /* It never came to that change. */
                power_back = false;
                if (way == CUT && !whole) {
                    /* The list was not written yet, so the word is lost with
                     * the bytes, also if all of them are there. */
                    start();
                    after(there);
                    const uint8_t *which;
                    (void)(opens("app", &which) == S3_APPS_READY ? ++kept : ++asked);
                    continue;
                }
                power = -1;
                if (why != S3_APPS_READY) {
                    after(there);
                    continue;
                }
                const uint8_t *which;
                CHECK(allowed(next) && !allowed(old));
                why = opens("app", &which);
                /* An old build that could not be taken away asks. */
                CHECK(which && why == (which == next ? S3_APPS_READY : S3_APPS_ASKS));
                CHECK(!whole || which == next);
            }
        }
    CHECK(kept && asked);
}

/* The power goes while the list is written, after the install. */
static void broken_store(void)
{
    unsigned lost = 0, saved = 0;
    for (unsigned partial = 0; partial < 3; ++partial) {
        bool whole = false;
        for (unsigned at = 1; !whole; ++at) {
            CHECK(at < 1000);
            fresh();
            CHECK_EQ(install(old), S3_APPS_READY);
            CHECK(s3_store_flush());
            CHECK_EQ(install(next), S3_APPS_READY);
            reset_io();
            nor.fail_change = at;
            nor.partial = partial;
            whole = s3_store_flush();
            start();
            CHECK(holds(next) && allowed(next) != allowed(old));
            const uint8_t *which;
            CHECK_EQ(opens("app", &which), allowed(next) ? S3_APPS_READY : S3_APPS_ASKS);
            CHECK(which == next);
            ++*(allowed(next) ? &saved : &lost);
        }
    }
    CHECK(lost && saved);
}

/* What transfer_view shows about packages, between margins of 10 pixels. */
static void texts(void)
{
    static const struct {
        text_t text;
        const gfx_font_t *font;
    } shown[] = {
        {TEXT_CARD_OUT_USB, &gfx_font_inter_12_600},
        {TEXT_CARD_OUT_USB_OFF, &gfx_font_inter_15_600},
        {TEXT_CARD_OUT_RESERVED_SHORT, &gfx_font_inter_15_600},
        {TEXT_CARD_OUT_UNLISTED_SHORT, &gfx_font_inter_15_600},
        {TEXT_FULL, &gfx_font_inter_15_600},
        {TEXT_CARD_CHANGED, &gfx_font_inter_15_600},
    };
    for (unsigned l = 0; l < TEXT_LANGUAGES; ++l)
        for (unsigned i = 0; i < sizeof shown / sizeof *shown; ++i) {
            const char *s = text_in(text_codes[l], shown[i].text);
            int width = gfx_text_width(shown[i].font, s, strlen(s), 0);
            if (!s[0] || width > 220)
                printf("%s: %d pixels: %s\n", text_codes[l], width, s);
            CHECK(s[0] && width <= 220);
        }
}

int main(void)
{
    files_fixture(true);
    make(old, "app", 1);
    make(next, "app", 2);
    make(other, "other", 3);
    refused();
    installs();
    no_room();
    no_word();
    broken_flash();
    broken_store();
    texts();
    TEST_END();
}
