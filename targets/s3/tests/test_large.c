/* The start and the end of a large app in app_host.c, over a model of the
 * arena (arena_model.h): it opens in the turn that gets the memory, nobody
 * gets the page before that, and every way out gives the memory back. The
 * library, the services and the devices are stand-ins. Then the same for
 * os_become, which closes one table of a package and opens another, and for
 * the pages of flash that a table can have for its data.
 * tests/large_preview.h has the desktop around it. */
#include "../app_host.c"
#include "arena_model.h"
#include "test.h"

/* ---- Stand-ins ---- */

static int64_t clock_us = 5000000;
static unsigned lookups, released;
static unsigned files_gone, files_stay; /* Ends of a table after which no file is open, or a temporary one may be. */
static bool ask, stuck; /* The consent page is due. A service keeps its lease. */
static bool genuine; /* What the gate says of the next app's package. */
static bool drive; /* The card is lent to a computer. */
static uint32_t lent_room;
static const char *crash_id;
static bool portal;     /* The Portal over USB runs. */
static unsigned yields; /* The times it ended an install. */
static bool full;       /* The flash takes no value. */
static const char *focus;
static unsigned focused; /* How often the notifications heard of the app. */
static s3_preferences_t preferences = {.language = "en"};

enum { SMALL, LARGE, LARGEST, OVER_STATE, OVER_BLOCK, LIBRARY };
static const os_app_t apps[LIBRARY];

/* The open app's view of its memory. */
static struct {
    unsigned opens, closes, keys, draws;
    void *state, *block;
    size_t size;
    os_became_t became;
} seen;

/* What the open app asks os_become for, in its next key() or draw(). */
static struct {
    const os_app_t *to;
    const void *keeps; /* With os_become_with. */
    size_t size;
    bool says; /* The answer. */
} wish;

/* The library's pages for data of the open table. */
static struct {
    unsigned starts, adds, ends;
    uint32_t size, last;
    bool lent, fails;
    bool stops; /* In os_flash_start, which ends an install too. */
} flash;
enum { FREE = 300000, IN_ONE = 200000 };

/* What any table can do with them, in every one of its calls. */
static void uses_flash(void)
{
    size_t longest = 1;
    bool inside = arena.in_call;
    CHECK(os_flash_room(&longest) == FREE && longest == IN_ONE && os_flash_room(NULL) == FREE);
    unsigned starts = flash.starts, stopped = yields;
    flash.stops = true;
    CHECK(!os_flash_start(SIZE_MAX) && flash.starts == starts); /* No size that the library would cut short. */
    CHECK(!os_flash_start(IN_ONE + 1) && os_flash_start(IN_ONE) && flash.size == IN_ONE);
    flash.stops = false;
    CHECK(flash.starts == starts + 2 && yields == stopped + 2);
    yields = stopped;
    CHECK(os_flash_add("x", OS_FLASH_STEP) == &flash && flash.last == OS_FLASH_STEP);
    CHECK(os_flash_add("x", 1) == &flash && flash.last == 1);
    CHECK(!os_flash_add("x", OS_FLASH_STEP + 1) && !flash.last && !os_flash_add("x", SIZE_MAX) && !flash.last);
    flash.fails = true;
    CHECK(!os_flash_add("x", 1));
    flash.fails = false;
    CHECK_EQ(arena.in_call, inside);
}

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
    seen.became = os_became();
    ++seen.opens;
    os_typing(true);
    CHECK(!os_become(&apps[SMALL])); /* Neither here nor in close(). */
    CHECK(!flash.lent); /* Nothing of the table before. */
    uses_flash();
}

static void app_close(void *app)
{
    CHECK(same(app));
    CHECK(arena.in_call == arena.emulator);
    CHECK(os_became() == seen.became && !os_become(&apps[SMALL]));
    CHECK_EQ(os_save("last", "1", 1), !full);
    CHECK(flash.lent);
    uses_flash();
    ++seen.closes;
    released = 0;
}

static void wishes(void)
{
    if (wish.to)
        wish.says = wish.size ? os_become_with(wish.to, wish.keeps, wish.size) : os_become(wish.to);
    wish.to = NULL;
    wish.size = 0;
}

static bool app_key(void *app, const os_key_t *key, int64_t now)
{
    (void)now;
    CHECK(same(app));
    CHECK(arena.in_call == arena.emulator);
    ++seen.keys;
    wishes();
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
    uses_flash();
    ++seen.draws;
    wishes();
    return now;
}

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
void s3_files_release(void)
{
    ++files_gone;
    if (active)
        ends();
    else
        CHECK(!arena.taken); /* The app ends between two tables. */
}
void s3_files_release_named(void)
{
    ++files_stay;
    ends();
}

uint32_t s3_apps_data_room(uint32_t *longest)
{
    *longest = IN_ONE;
    return FREE;
}
bool s3_apps_data_start(uint32_t size)
{
    CHECK(seen.opens == seen.closes || *s3_app_id());
    ++flash.starts;
    flash.size = size;
    return flash.lent = size <= IN_ONE;
}
const void *s3_apps_data_add(const void *bytes, uint32_t n)
{
    CHECK(bytes && !arena.in_call); /* Storage is no part of an emulator's time. */
    ++flash.adds;
    flash.last = n;
    return n && !flash.fails ? &flash : NULL;
}
/* Last of all: nothing that the app began may still read there. */
void s3_apps_data_end(void)
{
    CHECK(released == 10 && seen.closes == seen.opens);
    flash.lent = false;
    ++flash.ends;
}
void s3_notice_focus(const char *id)
{
    focus = id;
    ++focused;
}

void s3_crash_app(const char *id, const char *version)
{
    (void)version;
    crash_id = id;
}

const s3_preferences_t *s3_preferences(void) { return &preferences; }
bool s3_portal_on(void) { return portal; }
void s3_portal_yield(void)
{
    CHECK(flash.stops || seen.closes == seen.opens);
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
    return !full;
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

/* Without an open table nobody gets pages for data. */
static void no_flash(void)
{
    size_t longest = 1;
    unsigned calls = flash.starts + flash.adds, stopped = yields;
    CHECK(!flash.lent && !os_flash_room(&longest) && !longest && !os_flash_room(NULL));
    CHECK(!os_flash_start(1) && !os_flash_add("x", 1) && flash.starts + flash.adds == calls);
    CHECK_EQ(yields, stopped);
}

static void idle(void)
{
    CHECK(!*s3_app_id() && !s3_app_waiting() && !crash_id && !s3_app_typing() && lends(true));
    CHECK(network(false) && !official); /* The next app starts without this one's verdict. */
    CHECK(!arena.taking && !arena.taken && arena.gives == arena.takes);
    CHECK_EQ(s3_app_opening(turn()), S3_APPS_GONE);
    CHECK(!s3_app_changes() && !s3_app_changing() && !s3_app_change_back() && !focus && !opening);
    CHECK_EQ(s3_app_change(turn()), S3_APPS_GONE);
    size_t size = 1;
    CHECK(!os_memory(&size) && !size);
    CHECK_EQ(seen.closes, seen.opens);
    no_flash();
    CHECK_EQ(flash.ends, seen.closes);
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
    CHECK(network(true) && seen.became == OS_BECAME_NOTHING && focus);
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

/* ---- os_become ---- */

/* Package `k` goes on with the table apps[t], which has clean memory and all
 * that an app has after a launch. Then it uses its memory. */
static void goes_on(int k, int t, os_became_t how)
{
    os_asks_t asks;
    os_asks(apps[t].memory, &asks);
    CHECK(!strcmp(s3_app_id(), packages[k].id) && crash_id && !s3_app_waiting() && !opening);
    CHECK(seen.became == how && os_became() == how);
    CHECK(seen.state == (asks.block ? (void *)arena.state : page.bytes) && arena.taken == (asks.block != 0));
    CHECK(seen.block == (asks.block ? arena.block : NULL) && seen.size >= asks.block);
    CHECK(zeros(seen.state, asks.state) && zeros(seen.block, seen.size));
    CHECK_EQ(lent_room, asks.block ? 0 : OS_APP_PAGE - ((asks.state + 15) & ~15u));
    CHECK(network(true) && lends(false) && s3_app_typing());
    memset(seen.state, 0x5A, asks.state);
    if (seen.block)
        memset(seen.block, 0xA5, seen.size);
    unsigned keys = seen.keys, draws = seen.draws;
    CHECK(s3_app_key('a', clock_us) && s3_app_draw(NULL, clock_us, NULL) == clock_us);
    CHECK(seen.keys == keys + 1 && seen.draws == draws + 1);
}

/* The open table asks for apps[t]. Nothing happens to it in that call, and
 * after that no other one reaches it. */
static void asks_for(int t, bool draws)
{
    unsigned opens = seen.opens, closes = seen.closes;
    wish.to = &apps[t];
    wish.says = false;
    if (draws)
        s3_app_draw(NULL, clock_us, NULL);
    else
        CHECK(s3_app_key(S3_KEY_ESC, clock_us)); /* This Esc is not for the system. */
    CHECK(wish.says && s3_app_changes() && !s3_app_changing() && !s3_app_waiting());
    unsigned keys = seen.keys, drawn = seen.draws;
    CHECK(s3_app_key(S3_KEY_ESC, clock_us) && s3_app_draw(NULL, clock_us, NULL) == OS_NEVER);
    CHECK(seen.keys == keys && seen.draws == drawn && seen.opens == opens && seen.closes == closes);
    CHECK(*s3_app_id());
}

/* One more turn without a table. To the rest of the system the app is open. */
static void between(int answer, int k)
{
    unsigned looks = lookups, keys = seen.keys, draws = seen.draws;
    CHECK_EQ(answer, S3_APPS_WAIT);
    CHECK_EQ(seen.opens, seen.closes);
    CHECK(s3_app_waiting() && s3_app_changing() && !s3_app_changes() && !strcmp(s3_app_id(), packages[k].id));
    CHECK(!strcmp(s3_app_name(), packages[k].name) && s3_app_playing() == (k == LARGEST));
    CHECK(!crash_id && !s3_app_typing() && !s3_app_tilted() && lends(false) && network(false) && !os_memory(NULL));
    CHECK(!s3_app_key('a', clock_us) && s3_app_draw(NULL, clock_us, NULL) == OS_NEVER);
    CHECK(seen.keys == keys && seen.draws == draws && !os_become(&apps[SMALL]));
    no_flash();
    CHECK(s3_app_open(SMALL, clock_us) == S3_APPS_GONE && lookups == looks);
}

/* From the open table to apps[t], which waits `turns` if it is large. */
static void becomes(int k, int t, int turns, bool draws)
{
    unsigned closes = seen.closes, told = focused, looks = lookups;
    arena.turns = turns;
    asks_for(t, draws);
    int answer = s3_app_change(turn());
    CHECK(seen.closes == closes + 1 && released == 10);
    for (int i = 0; i < turns && t != SMALL; ++i) {
        between(answer, k);
        answer = s3_app_opening(turn());
    }
    CHECK_EQ(answer, S3_APPS_READY);
    goes_on(k, t, OS_BECAME_THIS);
    /* No look into the library, and so no question. */
    CHECK(seen.closes == closes + 1 && focused == told && lookups == looks);
}

static void starts(int k)
{
    arena.turns = 0;
    ask = false;
    CHECK_EQ(s3_app_open(k, turn()), S3_APPS_READY);
    goes_on(k, k, OS_BECAME_NOTHING);
    ask = true; /* Whoever asks now gets a question. */
}

static void leaves(void)
{
    s3_app_close();
    ask = false;
    idle();
}

static void to_and_fro(void)
{
    static const int pairs[][2] = {{SMALL, LARGE}, {LARGE, SMALL}, {LARGEST, SMALL}, {LARGEST, LARGE}, {SMALL, SMALL}};
    for (unsigned p = 0; p < sizeof pairs / sizeof *pairs; ++p) {
        int k = pairs[p][0], other_one = pairs[p][1];
        starts(k);
        for (int i = 0; i < 25; ++i) {
            becomes(k, other_one, i % 5, i & 1);
            becomes(k, k, i % 3, i & 2);
        }
        leaves();
        small();
    }
}

/* The large table gets no memory: the one before it is back in the next turn
 * and knows why. Twice, as the second time must be like the first. */
static void gets_nothing(void)
{
    for (int turns = 0; turns < 3; ++turns) {
        starts(SMALL);
        for (int i = 0; i < 2; ++i) {
            unsigned opens = seen.opens;
            arena.turns = turns;
            arena.refuse = true;
            asks_for(LARGE, i);
            int answer = s3_app_change(turn());
            for (int n = 0; n < turns; ++n) {
                between(answer, SMALL);
                answer = s3_app_opening(turn());
            }
            between(answer, SMALL);
            CHECK_EQ(++arena.gives, arena.takes); /* arena.c lets go by itself. */
            arena.refuse = false;
            CHECK_EQ(s3_app_opening(turn()), S3_APPS_READY);
            CHECK_EQ(seen.opens, opens + 1);
            goes_on(SMALL, SMALL, OS_BECAME_BACK);
        }
        becomes(SMALL, LARGE, turns, false);
        leaves();
    }
    /* Between two large tables, where there is none for the way back either. */
    starts(LARGE);
    arena.turns = 0;
    arena.refuse = true;
    asks_for(LARGEST, false);
    between(s3_app_change(turn()), LARGE);
    CHECK_EQ(s3_app_opening(turn()), S3_APPS_BUSY);
    arena.gives += 2;
    arena.refuse = false;
    leaves();
}

/* The Portal has the memory of a large table, and the app stays as it is. It
 * can also begin after the app has asked, up to the last turn of the wait. */
static void beside_portal(void)
{
    enum { TURNS = 3 };
    starts(SMALL);
    portal = true;
    for (int i = 0; i < 2; ++i) {
        wish.to = &apps[LARGE];
        wish.says = true;
        s3_app_key('b', clock_us);
        CHECK(!wish.says && !s3_app_changes() && s3_app_denied() && !s3_app_denied());
    }
    becomes(SMALL, SMALL, 0, false);
    for (int at = 0; at <= TURNS; ++at) {
        portal = false;
        arena.turns = TURNS;
        asks_for(LARGE, false);
        portal = !at;
        int answer = s3_app_change(turn());
        for (int i = 0; i < at; ++i) {
            between(answer, SMALL);
            portal = i + 1 == at;
            answer = s3_app_opening(turn());
        }
        between(answer, SMALL);
        CHECK_EQ(s3_app_opening(turn()), S3_APPS_READY);
        goes_on(SMALL, SMALL, OS_BECAME_BACK);
    }
    leaves();
    /* A large table cannot come back to it. */
    portal = false;
    starts(LARGE);
    asks_for(LARGEST, false);
    portal = true;
    between(s3_app_change(turn()), LARGE);
    CHECK_EQ(s3_app_opening(turn()), S3_APPS_PORTAL);
    leaves();
    portal = false;
}

static void no_table(void)
{
    static const os_app_t elsewhere = APP(3000), old = {SUMIOS_API + 1, 3000, app_open, app_close, app_key, app_draw};
    const os_app_t *bad[] = {NULL, &elsewhere, &old, &apps[OVER_STATE], &apps[OVER_BLOCK],
                             (const os_app_t *)(const void *)page.bytes};
    arena_tables[3] = &old;
    starts(SMALL);
    CHECK(!os_become(&apps[LARGE])); /* In no call of the app. */
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i)
        for (int draws = 0; draws < 2; ++draws) {
            unsigned closes = seen.closes;
            wish.to = bad[i];
            wish.says = true;
            if (draws)
                s3_app_draw(NULL, clock_us, NULL);
            else
                CHECK(!s3_app_key(S3_KEY_ESC, clock_us));
            CHECK((!bad[i] || !wish.says) && !s3_app_changes() && !s3_app_denied() && seen.closes == closes);
        }
    becomes(SMALL, LARGE, 1, false);
    leaves();
}

/* The first one counts. */
static bool twice_key(void *app, const os_key_t *key, int64_t now)
{
    (void)key, (void)now;
    CHECK(same(app));
    CHECK(!os_become(NULL) && os_become(&apps[LARGE]));
    CHECK(!os_become(&apps[LARGE]) && !os_become(&apps[SMALL]) && !os_become(NULL));
    return false;
}

static void twice(void)
{
    static const os_app_t two = {SUMIOS_API, 2000, app_open, app_close, twice_key, app_draw};
    arena_tables[3] = &two;
    starts(SMALL);
    arena.turns = 1;
    wish.to = &two;
    s3_app_key('b', clock_us);
    CHECK_EQ(s3_app_change(turn()), S3_APPS_READY);
    CHECK(wish.says && lent_room == OS_APP_PAGE - 2000);
    CHECK(s3_app_key(S3_KEY_ESC, clock_us));
    between(s3_app_change(turn()), SMALL);
    CHECK_EQ(s3_app_opening(turn()), S3_APPS_READY);
    goes_on(SMALL, LARGE, OS_BECAME_THIS);
    leaves();
}

/* The app ends with the button or for another reason: after it has asked, in
 * every turn of the wait, and on the way back. The flash was full when the
 * first table closed, and that is known at the end. */
static void ends_between(void)
{
    enum { TURNS = 4 };
    starts(SMALL);
    asks_for(LARGE, false);
    leaves();
    CHECK(!s3_app_lost());
    for (int at = 0; at < TURNS; ++at)
        for (int back = 0; back < 4; ++back) {
            starts(SMALL);
            arena.turns = TURNS;
            full = true;
            asks_for(LARGE, false);
            int answer = s3_app_change(turn());
            full = false;
            for (int i = 0; i < at; ++i) {
                between(answer, SMALL);
                answer = s3_app_opening(turn());
            }
            between(answer, SMALL);
            if (back == 3) {
                /* The drive waits for an app that has an id, so this is only
                 * for the case that it ever does not. */
                drive = true;
                CHECK_EQ(s3_app_opening(turn()), S3_APPS_NO_CARD);
                drive = false;
            } else if (back) {
                CHECK(s3_app_change_back() && !s3_app_change_back());
                between(S3_APPS_WAIT, SMALL);
            }
            if (back == 2) {
                CHECK_EQ(s3_app_opening(turn()), S3_APPS_READY);
                goes_on(SMALL, SMALL, OS_BECAME_BACK);
                becomes(SMALL, LARGE, at, true);
            }
            leaves();
            CHECK(s3_app_lost() && !s3_app_lost());
        }
}

/* A service of the table before keeps its part of the page for a while. */
static void page_stuck(void)
{
    starts(SMALL);
    stuck = true;
    asks_for(SMALL, false);
    int answer = s3_app_change(turn());
    for (int i = 0; i < 300; ++i) {
        between(answer, SMALL);
        answer = s3_app_opening(turn());
    }
    stuck = false;
    between(answer, SMALL);
    CHECK_EQ(s3_app_opening(turn()), S3_APPS_READY);
    goes_on(SMALL, SMALL, OS_BECAME_THIS);
    leaves();
}

/* ---- os_become_with ---- */

static uint8_t keeps[OS_KEPT_MAX + 1], gets[OS_KEPT_MAX];

static bool nothing_kept(void)
{
    static const kept_t none;
    return !memcmp(&kept_bytes, &none, sizeof none) && !os_kept(gets, sizeof gets);
}

/* The next change takes `size` bytes along. */
static void with(size_t size)
{
    for (size_t i = 0; i < size; ++i)
        keeps[i] = (uint8_t)(i * 7 + size);
    wish.keeps = keeps;
    wish.size = size;
}

static bool got(size_t size)
{
    memset(gets, 0, sizeof gets);
    return !os_kept(gets, size - 1) && !os_kept(NULL, size) && os_kept(gets, size) == size && !memcmp(gets, keeps, size);
}

static void keeps_over(void)
{
    static const size_t sizes[] = {1, 3, 1000, OS_KEPT_MAX};
    starts(SMALL);
    CHECK(nothing_kept() && !os_become_with(&apps[LARGE], keeps, 4)); /* In no call of the app. */
    for (unsigned i = 0; i < 12; ++i) {
        /* To a large table, which waits, and back. It is read once, also by itself when nobody reads it. */
        size_t size = sizes[i % 4];
        unsigned gone = files_gone, stay = files_stay;
        with(size);
        becomes(SMALL, LARGE, (int)i % 3, i & 1);
        CHECK(files_gone == gone && files_stay == stay + 1);
        if (i % 3)
            CHECK(got(size) && nothing_kept());
        becomes(SMALL, SMALL, 0, i & 2);
        CHECK(nothing_kept() && files_gone == gone + 1 && files_stay == stay + 1);
    }
    /* What it cannot keep: then the table stays. */
    for (int i = 0; i < 3; ++i) {
        with(i == 2 ? OS_KEPT_MAX + 1 : 8);
        wish.keeps = i == 1 ? NULL : keeps;
        wish.to = i ? &apps[LARGE] : &apps[OVER_BLOCK];
        wish.says = true;
        s3_app_key('b', clock_us);
        CHECK(!wish.says && !s3_app_changes() && nothing_kept());
    }
    /* No memory for the large one: the table gets its own back, with its files. */
    unsigned gone = files_gone;
    arena.turns = 1;
    arena.refuse = true;
    with(900);
    asks_for(LARGE, false);
    between(s3_app_change(turn()), SMALL);
    CHECK(!os_kept(gets, sizeof gets)); /* Nobody is open who could have it. */
    between(s3_app_opening(turn()), SMALL);
    ++arena.gives;
    arena.refuse = false;
    CHECK_EQ(s3_app_opening(turn()), S3_APPS_READY);
    goes_on(SMALL, SMALL, OS_BECAME_BACK);
    CHECK(files_gone == gone && got(900) && nothing_kept());
    /* Home before the change, between the tables and after it: no file and no byte is left. */
    for (int at = 0; at < 3; ++at) {
        arena.turns = at == 1 ? 9 : 0;
        with(700);
        asks_for(LARGE, false);
        CHECK(!os_kept(gets, sizeof gets));
        if (at)
            s3_app_change(turn());
        gone = files_gone;
        leaves();
        CHECK(files_gone == gone + 1 && nothing_kept());
        starts(SMALL);
    }
    leaves();
    memset(&kept_bytes, 0xA5, sizeof kept_bytes); /* As after power-up. */
    s3_app_forget_kept();
    CHECK(nothing_kept());
}

static void other_table(void)
{
    for (int i = SMALL; i <= LARGEST; ++i)
        arena_tables[i] = &apps[i];
    to_and_fro();
    gets_nothing();
    beside_portal();
    no_table();
    twice();
    ends_between();
    page_stuck();
    keeps_over();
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
    other_table();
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
