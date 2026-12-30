/* The start and the end of a large app in app_host.c, over a model of the
 * arena (arena_model.h): it opens in the turn that gets the memory, nobody
 * gets the page before that, and every way out gives the memory back. The
 * library, the services and the devices are stand-ins. tests/large_preview.h
 * has the desktop around it. */
#include "../app_host.c"
#include "arena_model.h"
#include "test.h"

/* ---- Stand-ins ---- */

static int64_t clock_us = 5000000;
static unsigned lookups, released;
static bool ask, stuck; /* The consent page is due. A service keeps its lease. */
static bool genuine; /* What the gate says of the next app's package. */
static bool drive; /* The card is lent to a computer. */
static uint32_t lent_room;
static const char *crash_id;
static bool portal;     /* The Portal over USB runs. */
static unsigned yields; /* The times it ended an install. */
static s3_preferences_t preferences = {.language = "en"};

/* The open app's view of its memory. */
static struct {
    unsigned opens, closes, keys, draws;
    void *state, *block;
    size_t size;
} seen;

static bool same(void *app)
{
    size_t size = 1;
    void *block = os_memory(&size);
    return app == seen.state && block == seen.block && size == seen.size && os_memory(NULL) == block;
}

static void app_open(void *app, int64_t now)
{
    CHECK_EQ(now, clock_us);
    CHECK(arena.in_call == arena.emulator);
    CHECK(!strcmp(s3_app_id(), crash_id ? crash_id : "?"));
    seen.state = app;
    seen.block = os_memory(&seen.size);
    ++seen.opens;
    os_typing(true);
}

static void app_close(void *app)
{
    CHECK(same(app));
    CHECK(arena.in_call == arena.emulator);
    ++seen.closes;
    released = 0;
}

static bool app_key(void *app, const os_key_t *key, int64_t now)
{
    (void)now;
    CHECK(same(app));
    CHECK(arena.in_call == arena.emulator);
    ++seen.keys;
    return key->code != S3_KEY_ESC;
}

static int64_t app_draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)s;
    CHECK(same(app));
    CHECK(arena.in_call == arena.emulator);
    if (arena.emulator) {
        CHECK(os_save("pause", "1", 1));
        CHECK(arena.in_call);
    }
    ++seen.draws;
    return now;
}

enum { SMALL, LARGE, LARGEST, OVER_STATE, OVER_BLOCK, LIBRARY };
#define APP(asks) {SUMIOS_API, asks, app_open, app_close, app_key, app_draw}
static const os_app_t apps[LIBRARY] = {
    [SMALL] = APP(3000),
    [LARGE] = APP(OS_LARGE(3000, 160 * 1024)),
    [LARGEST] = APP(OS_LARGE(OS_STATE_MAX, OS_BLOCK_MAX)),
    [OVER_STATE] = APP(OS_LARGE(OS_STATE_MAX + 1, 1024)),
    [OVER_BLOCK] = APP(OS_LARGE(0, OS_BLOCK_MAX + 1)),
};
static _Alignas(16) os_package_t packages[LIBRARY];

s3_apps_open_t s3_apps_open(int k, uint8_t *work, const os_app_t **app, const os_package_t **p)
{
    CHECK_EQ(yields, ++lookups); /* The library writes only after an install has ended. */
    memset(work, 0x77, S3_APPS_WORK);
    snprintf(packages[k].id, sizeof packages[k].id, "app-%d", k);
    snprintf(packages[k].name, sizeof packages[k].name, "App %d", k);
    *app = &apps[k];
    *p = &packages[k];
    return S3_APPS_READY;
}

bool direct_app(const char *id)
{
    (void)id;
    return false;
}

size_t rules_section(const char *section, size_t room)
{
    (void)section, (void)room;
    return 0;
}

void s3_account_cover(gfx_surface_t *s)
{
    (void)s;
}

bool s3_consent_due(const os_app_t *app, const os_package_t *p, bool *verdict, int64_t now)
{
    (void)app, (void)p, (void)now;
    CHECK_EQ(arena.taking, false); /* The owner is asked before the take. */
    *verdict = genuine;
    return ask;
}

s3_apps_open_t s3_apps_open_flash(int k, uint8_t *work, const os_app_t **app, const os_package_t **p)
{
    return s3_apps_open(k, work, app, p);
}

bool s3_sideload_asks(const s3_apps_question_t *question, int64_t now)
{
    (void)question, (void)now;
    return false;
}

void s3_apps_digest(const os_package_t *p, uint8_t sha256[32])
{
    (void)p, (void)sha256;
    abort();
}

const char *catalog_name(const os_package_t *p, const char *language)
{
    CHECK(!strcmp(language, "en"));
    return p->name;
}

bool blocks_lent(void) { return drive; }

static void *spare; /* What s3_app_spare gave the microphone. */

bool svc_room_recall(void)
{
    CHECK(!spare); /* It has no holder that a recall could cancel. */
    if (!stuck)
        lent_room = 0;
    return !stuck;
}

void svc_room_lend(void *base, size_t size)
{
    CHECK((uint8_t *)base + size == page.bytes + sizeof page.bytes);
    lent_room = (uint32_t)size;
}

void *svc_room_scratch(size_t size)
{
    CHECK(!spare);
    return spare = size <= lent_room ? page.bytes + sizeof page.bytes - size : NULL;
}

void svc_room_return(void *lease)
{
    CHECK(lease && lease == spare);
    spare = NULL;
}

/* What ends with the open app ends while its memory is still its own. */
static void ends(void)
{
    ++released;
    CHECK(seen.closes == seen.opens && !!seen.block == arena.taken);
}
void connect_end_app(void) { ends(); }
void chat_end_app(void) { ends(); }
void play_end_app(void) { ends(); }
void s3_ir_close(void) { ends(); }
void s3_hid_close(void) { ends(); }
void s3_vault_close(void) { ends(); }
void s3_pcm_close(void)
{
    ends();
    if (spare)
        s3_app_spare_back(spare);
}
void s3_notes_close(void) { ends(); }
void s3_play_forget(void) { ends(); }
void s3_files_release(void) { ends(); }
void s3_notice_focus(const char *id) { (void)id; }

void s3_crash_app(const char *id, const char *version)
{
    (void)version;
    crash_id = id;
}

const s3_preferences_t *s3_preferences(void) { return &preferences; }
bool s3_portal_on(void) { return portal; }
void s3_portal_yield(void)
{
    CHECK_EQ(seen.closes, seen.opens);
    ++yields;
}
enum s3_storage s3_storage(void) { return S3_FLASH; }
const char *s3_apps_network(const os_package_t *p, size_t *room)
{
    *room = sizeof p->name;
    return p->name;
}
size_t s3_app_load(const char *id, const char *name, void *data, size_t size)
{
    (void)id, (void)name, (void)data, (void)size;
    return 0;
}
bool s3_app_save(const char *id, const char *name, const void *data, size_t size)
{
    (void)id, (void)name, (void)data, (void)size;
    CHECK(!arena.in_call);
    return true;
}
bool s3_save(unsigned key, const void *data, size_t size)
{
    (void)key, (void)data, (void)size;
    return true;
}

/* ---- Help ---- */

static int64_t turn(void)
{
    return clock_us += 4000;
}

/* Whether os_http gets the open app's hosts, with the verdict of this start. */
static bool network(bool open)
{
    size_t room;
    bool verdict = !genuine;
    const char *section = app_network(&room, &verdict);
    return open ? section && verdict == genuine : !section;
}

/* Whether everything that lends the page or the library's state does. */
static bool lends(bool yes)
{
    void *all[] = {s3_app_buffer(1), s3_app_buffer(OS_APP_PAGE), s3_app_staging(1), s3_app_library_memory(),
                   s3_home_frame()};
    for (unsigned i = 0; i < sizeof all / sizeof *all; ++i)
        if (!!all[i] != yes)
            return false;
    return true;
}

static void idle(void)
{
    CHECK(!*s3_app_id() && !s3_app_waiting() && !crash_id && !s3_app_typing() && lends(true));
    CHECK(network(false) && !official); /* The next app starts without this one's verdict. */
    CHECK(!arena.taking && !arena.taken && arena.gives == arena.takes);
    CHECK_EQ(s3_app_opening(turn()), S3_APPS_GONE);
    size_t size = 1;
    CHECK(!os_memory(&size) && !size);
    CHECK_EQ(seen.closes, seen.opens);
}

/* One more turn in which app `k` still has to wait. */
static void waits(int answer, int k)
{
    unsigned opens = seen.opens, looks = lookups;
    CHECK_EQ(answer, S3_APPS_WAIT);
    CHECK(s3_app_waiting() && !strcmp(s3_app_waiting(), packages[k].name));
    CHECK(!*s3_app_id() && !crash_id && lends(false) && network(false));
    CHECK(!s3_app_key('a', clock_us) && s3_app_draw(NULL, clock_us, NULL) == OS_NEVER);
    CHECK(s3_app_open(SMALL, clock_us) == S3_APPS_GONE && lookups == looks && seen.opens == opens);
    CHECK(!os_memory(NULL));
}

static bool zeros(const void *p, size_t n)
{
    return arena_all(p, n, 0);
}

/* The open large app `k`, which then uses all it got, and its end. */
static void runs(int k)
{
    const uint32_t own = apps[k].memory & 0xFFFF, block = (apps[k].memory >> 16) * 1024;
    CHECK(!strcmp(s3_app_id(), packages[k].id) && !s3_app_waiting() && lends(false) && s3_app_typing());
    CHECK(seen.state == arena.state && seen.block == arena.block && seen.size >= block);
    CHECK(zeros(seen.state, own) && zeros(seen.block, seen.size));
    CHECK_EQ(arena.asked, own);
    CHECK(!arena.in_call && arena.emulator == (k == LARGEST));
    CHECK_EQ(lent_room, 0); /* No part of the page for a service. */
    CHECK(network(true));
    memset(seen.state, 0x5A, own);
    memset(seen.block, 0xA5, seen.size);
    CHECK(s3_app_key('a', clock_us) && s3_app_draw(NULL, clock_us, NULL) == clock_us);
    CHECK_EQ(s3_app_open(SMALL, clock_us), S3_APPS_GONE);
    uint32_t lent_before = s3_app_page_lent();
    s3_app_close();
    CHECK_EQ(released, 10);
    CHECK_EQ(s3_app_page_lent(), lent_before);
    idle();
}

/* ---- Tests ---- */

static void small(void)
{
    int takes = arena.takes;
    memset(page.bytes, 0x33, sizeof page.bytes);
    CHECK_EQ(s3_app_open(SMALL, turn()), S3_APPS_READY);
    CHECK(seen.state == page.bytes && !seen.block && !seen.size && zeros(page.bytes, 3000));
    CHECK_EQ(lent_room, OS_APP_PAGE - 3008);
    CHECK(network(true));
    CHECK(lends(false) && s3_app_key('a', clock_us) && s3_app_draw(NULL, clock_us, NULL) == clock_us);
    CHECK(s3_app_spare(8192) == page.bytes + sizeof page.bytes - 8192);
    s3_app_close();
    CHECK(!spare && !s3_app_spare(8192));
    CHECK_EQ(released, 10);
    CHECK(zeros(page.bytes, 3000));
    CHECK_EQ(arena.takes, takes);
    idle();
}

static void large(int k, int turns)
{
    arena.turns = turns;
    uint32_t lent_before = s3_app_page_lent();
    unsigned opens = seen.opens;
    int answer = s3_app_open(k, turn());
    for (int i = 0; i < turns; ++i) {
        waits(answer, k);
        answer = s3_app_opening(turn());
    }
    /* Opened by the very call that got the memory. */
    CHECK_EQ(answer, S3_APPS_READY);
    CHECK_EQ(seen.opens, opens + 1);
    CHECK(s3_app_page_lent() != lent_before); /* The library starts anew. */
    runs(k);
    small();
}

static void cancelled(void)
{
    enum { TURNS = 6 };
    for (int at = 0; at < TURNS; ++at) {
        arena.turns = TURNS;
        unsigned opens = seen.opens;
        int answer = s3_app_open(LARGE, turn());
        for (int i = 0; i < at; ++i)
            answer = s3_app_opening(turn());
        waits(answer, LARGE);
        s3_app_close();
        idle();
        CHECK_EQ(seen.opens, opens);
        large(LARGE, at % 2);
    }
}

static void refused(void)
{
    for (int turns = 0; turns < 3; ++turns) {
        arena.turns = turns;
        arena.refuse = true;
        unsigned opens = seen.opens;
        int answer = s3_app_open(LARGE, turn());
        for (int i = 0; i < turns; ++i) {
            waits(answer, LARGE);
            answer = s3_app_opening(turn());
        }
        CHECK_EQ(answer, S3_APPS_BUSY);
        CHECK_EQ(seen.opens, opens);
        CHECK_EQ(++arena.gives, arena.takes); /* arena.c lets go by itself. */
        arena.refuse = false;
        idle();
    }
    /* An image with a smaller arena than the app asks for. */
    arena.turns = 1;
    arena.room = 160 * 1024 - 16;
    waits(s3_app_open(LARGE, turn()), LARGE);
    CHECK_EQ(s3_app_opening(turn()), S3_APPS_BUSY);
    idle();
    arena.room = 160 * 1024;
    large(LARGE, 1);
    arena.room = 0;
}

static void words(void)
{
    int takes = arena.takes;
    CHECK_EQ(s3_app_open(OVER_STATE, turn()), S3_APPS_GONE);
    CHECK_EQ(s3_app_open(OVER_BLOCK, turn()), S3_APPS_GONE);
    CHECK_EQ(arena.takes, takes);
    idle();
}

/* The page with the question lies where the arena will be. */
static void consent(void)
{
    ask = true;
    for (int turns = 0; turns < 3; turns += 2) {
        int takes = arena.takes;
        CHECK_EQ(s3_app_open(LARGE, turn()), S3_APP_ASKS);
        CHECK(arena.takes == takes && !s3_app_waiting() && s3_app_staging(4096));
        idle();
        arena.turns = turns;
        int answer = s3_app_run(&apps[LARGE], &packages[LARGE], genuine, turn());
        for (int i = 0; i < turns; ++i) {
            waits(answer, LARGE);
            answer = s3_app_opening(turn());
        }
        CHECK_EQ(answer, S3_APPS_READY);
        runs(LARGE);
        CHECK_EQ(s3_app_run(&apps[SMALL], &packages[SMALL], genuine, turn()), S3_APPS_READY);
        CHECK(seen.state == page.bytes && arena.takes == takes + 1);
        s3_app_close();
    }
    ask = false;
}

/* A launch ends when the USB drive gets the card before the app is open: in
 * any turn of the wait, and behind the question, for a small app too. */
static void drive_first(void)
{
    enum { TURNS = 4 };
    unsigned opens = seen.opens, looks = lookups;
    int takes = arena.takes;
    drive = ask = true;
    CHECK_EQ(s3_app_open(LARGE, turn()), S3_APPS_NO_CARD); /* Before the question. */
    ask = false;
    CHECK_EQ(s3_app_open(SMALL, turn()), S3_APPS_NO_CARD);
    for (int k = SMALL; k <= LARGE; ++k)
        CHECK_EQ(s3_app_run(&apps[k], &packages[k], genuine, turn()), S3_APPS_NO_CARD);
    CHECK(lookups == looks && arena.takes == takes);
    idle();
    for (int at = 0; at < TURNS; ++at) {
        drive = false;
        arena.turns = at + 1; /* The next turn would have been READY for the last. */
        int answer = s3_app_open(LARGE, turn());
        for (int i = 0; i < at; ++i) {
            waits(answer, LARGE);
            answer = s3_app_opening(turn());
        }
        waits(answer, LARGE);
        int readies = arena.readies;
        drive = true;
        CHECK_EQ(s3_app_opening(turn()), S3_APPS_NO_CARD);
        CHECK_EQ(arena.readies, readies);
        idle();
    }
    CHECK_EQ(seen.opens, opens);
    drive = false;
    large(LARGE, 1);
}

static void nothing_free(void)
{
    unsigned looks = lookups;
    stuck = true;
    CHECK_EQ(s3_app_open(LARGE, turn()), S3_APPS_GONE);
    stuck = false;
    CHECK_EQ(lookups, looks);
    idle();
}

/* Small apps open and close beside the Portal, and the shell keeps the page.
 * A large one would get the Portal's memory, so it opens neither at once nor
 * behind the question, and nothing is taken for it. */
static void portal_runs(void)
{
    int takes = arena.takes;
    portal = true;
    small();
    s3_app_deny();
    CHECK(s3_app_denied() && !s3_app_denied());
    for (int i = 0; i < 2; ++i) {
        ask = i;
        CHECK_EQ(s3_app_open(LARGE, turn()), S3_APPS_PORTAL);
        CHECK_EQ(s3_app_open(LARGEST, turn()), S3_APPS_PORTAL);
        CHECK_EQ(s3_app_run(&apps[LARGE], &packages[LARGE], genuine, turn()), S3_APPS_PORTAL);
        idle();
    }
    ask = false;
    CHECK_EQ(arena.takes, takes);
    /* What an app asked for is not told about the next one. */
    CHECK_EQ(s3_app_open(SMALL, turn()), S3_APPS_READY);
    s3_app_deny();
    s3_app_close();
    CHECK(!s3_app_denied());
    idle();
    portal = false;
    s3_app_deny();
    CHECK(!s3_app_denied());
    large(LARGE, 2);
}

static void all(void)
{
    small();
    for (int turns = 0; turns < 5; ++turns)
        large(turns % 2 ? LARGE : LARGEST, turns);
    cancelled();
    refused();
    words();
    consent();
    drive_first();
    nothing_free();
    portal_runs();
    for (int i = 0; i < 20; ++i)
        large(LARGE, 2);
    CHECK_EQ(arena.gives, arena.takes);
}

#ifdef S3_BLE
/* A build with Bluetooth: its message lies over the open app's picture until
 * a key, which the app does not get. */
static s3_ble_says_t says;
static gfx_surface_t *covered;
s3_ble_says_t s3_ble_says(void) { return says; }
void s3_ble_read(void) { says = S3_BLE_SAYS_NOTHING; }
void s3_ble_cover(gfx_surface_t *s) { covered = s; }

static void message(void)
{
    static gfx_surface_t s;
    CHECK_EQ(s3_app_open(SMALL, turn()), S3_APPS_READY);
    unsigned keys = seen.keys, draws = seen.draws;
    covered = NULL;
    s3_app_draw(&s, clock_us, NULL);
    CHECK(covered == &s && seen.draws == draws + 1); /* after the app, on the same picture */
    says = S3_BLE_SAYS_WIFI;
    s3_app_event(&(os_key_t){.code = 'a', .kind = OS_RELEASE}, clock_us, NULL);
    CHECK(says && seen.keys == keys + 1); /* a key that was down before */
    CHECK(s3_app_key(S3_KEY_ESC, clock_us));
    CHECK(!says && seen.keys == keys + 1);
    CHECK(!s3_app_key(S3_KEY_ESC, clock_us) && seen.keys == keys + 2);
    s3_app_close();
}
#endif

int main(void)
{
    packages[LARGEST].header = sizeof(os_package_t);
    packages[LARGEST].group = OS_GROUP_EMULATORS;
#ifdef S3_BLE
    message();
#endif
    all();
    genuine = true;
    all();
    TEST_END();
}
