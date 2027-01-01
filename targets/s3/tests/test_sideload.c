/* The question before an app from outside starts and its list in Settings:
 * sideload.c, app_host.c, permit.c and the store on the NOR model are the
 * device's. The library is a stand-in that follows card/apps.h: one file on
 * the card and some packages in flash, and permit_says answers. test_apps.c
 * has the library itself. */
#include "screen.h"
#include "../sideload.c"
#include "../consent.h"
#include "../store.h"
#include "../svc/rules.h"
#include "../svc/svc.h"
#include "arena_model.h"
#include "files_disk.h"
#include "nor.h"
#include "sumios/connect.h"

/* ---- The library ---- */

typedef struct {
    os_package_t package;
    uint8_t sha256[SHA];
    bool there, official;
} build_t;
enum { PACKS = PERMIT_MAX + 3 };
static build_t flash[PACKS], card; /* `card` is the file of app 0. */
static bool room;            /* Flash has room for the file. */
static bool stuck;           /* An app does not go out of flash. */
static bool moved;           /* The list has another app first now. */
static unsigned copies, hashed, removed, servers, launches, homes, yields;
static char silenced[16];    /* Whose notifications went last. */
void s3_notify_gone(const char *id) { memcpy(silenced, id, strlen(id) + 1); }
static int before;           /* Runs before an open, for a file that changes. */
static uint8_t *worked;      /* Where the last question lies. */
#define question (*(s3_apps_question_t *)(void *)worked)
static bool titled;          /* An official app has the id. */
static desktop_t d;
static const gfx_scene_t *scene;
static bool portal, verdict;

static unsigned opens, app_keys;
static void app_open(void *app, int64_t now) { (void)app, (void)now; ++opens; }
static void app_close(void *app) { (void)app; }
static bool app_key(void *app, const os_key_t *key, int64_t now) { (void)app, (void)key, (void)now; ++app_keys; return false; }
static int64_t app_draw(void *app, gfx_surface_t *s, int64_t now) { (void)app, (void)s, (void)now; return OS_NEVER; }
static const os_app_t small_app = {SUMIOS_API, 64, app_open, app_close, app_key, app_draw};
static const os_app_t large_app = {SUMIOS_API, OS_LARGE(64, 160 * 1024), app_open, app_close, app_key, app_draw};
static const os_app_t *given;
static const uint8_t *opened; /* The SHA-256 of the build that runs. */

static build_t *of(const os_package_t *p) { return (build_t *)(void *)(uintptr_t)p; }

static s3_apps_open_t verdict_of(const build_t *b)
{
    return b->official ? S3_APPS_READY : permit_says(b->package.id, b->sha256);
}

static s3_apps_open_t ask(const build_t *b)
{
    question = (s3_apps_question_t){.size = b->package.size, .titled = titled};
    memcpy(question.sha256, b->sha256, SHA);
    memcpy(question.id, b->package.id, 16);
    memcpy(question.version, b->package.version, 16);
    return S3_APPS_ASKS;
}

static s3_apps_open_t run(const build_t *b, const os_app_t **app, const os_package_t **package)
{
    s3_apps_open_t why = verdict_of(b);
    if (why)
        return why == S3_APPS_ASKS ? ask(b) : why;
    *app = given;
    *package = &b->package;
    opened = b->sha256;
    return S3_APPS_READY;
}

s3_apps_open_t s3_apps_open_flash(int k, uint8_t *work, const os_app_t **app, const os_package_t **package)
{
    memset(work, 0x5a, S3_APPS_WORK);
    worked = work;
    CHECK_EQ(k, moved);
    return flash[0].there ? run(&flash[0], app, package) : S3_APPS_GONE;
}

s3_apps_open_t s3_apps_open(int k, uint8_t *work, const os_app_t **app, const os_package_t **package)
{
    memset(work, 0x5a, S3_APPS_WORK);
    worked = work;
    CHECK_EQ(k, moved);
    if (before && !--before)
        card.sha256[0] ^= 0xff;
    build_t *f = &flash[0];
    if (!card.there)
        return f->there ? run(f, app, package) : S3_APPS_NO_CARD;
    if (f->there && !memcmp(f->sha256, card.sha256, SHA))
        return run(f, app, package);
    s3_apps_open_t why = verdict_of(&card);
    if (why == S3_APPS_ASKS) {
        ask(&card);
        if (f->there) {
            memcpy(question.installed, f->sha256, SHA);
            question.replaces = true;
            question.flash = verdict_of(f) == S3_APPS_READY;
        }
        return why;
    }
    if (why || !room)
        return f->there ? run(f, app, package) : why ? why : S3_APPS_FULL;
    *f = card;
    ++copies;
    return run(f, app, package);
}

int s3_apps_find(const char *id)
{
    return (card.there && !strcmp(id, card.package.id)) || (flash[0].there && !strcmp(id, flash[0].package.id)) ? moved : -1;
}

library_app_t s3_apps_app(int k, const char *language)
{
    /* The name lies in the shelf, which the next call moves. */
    static char shelf[2][200];
    static unsigned turn;
    const build_t *b = card.there ? &card : &flash[0];
    CHECK_EQ(k, moved);
    char *at = shelf[++turn % 2];
    memset(shelf, '#', sizeof shelf);
    snprintf(at, sizeof shelf[0], "%s", catalog_name(&b->package, language));
    return (library_app_t){.id = b->package.id, .name = at};
}

const os_package_t *s3_apps_next(unsigned *at)
{
    while (*at < PACKS)
        if (flash[(*at)++].there)
            return &flash[*at - 1].package;
    return NULL;
}

void s3_apps_digest(const os_package_t *p, uint8_t sha[32])
{
    ++hashed;
    memcpy(sha, of(p)->sha256, SHA);
}

bool s3_apps_official(const char *id, uint32_t size, const uint8_t sha[32])
{
    for (unsigned i = 0; i < PACKS; ++i)
        if (flash[i].there && !strcmp(flash[i].package.id, id) && flash[i].package.size == size &&
            !memcmp(flash[i].sha256, sha, SHA))
            return flash[i].official;
    return false;
}

bool s3_apps_remove(const char *id)
{
    CHECK(yields); /* An install of the Portal ends first. */
    ++removed;
    for (unsigned i = 0; i < PACKS && !stuck; ++i)
        if (flash[i].there && !strcmp(flash[i].package.id, id))
            memset(&flash[i], 0, sizeof flash[i]);
    return !stuck;
}

const char *s3_apps_network(const os_package_t *p, size_t *size) { (void)p; *size = 0; return NULL; }

/* ---- The rest of the system ---- */

bool s3_portal_on(void) { return portal; }
void s3_portal_yield(void) { ++yields; }
void s3_home_leave(void) { ++homes; }
void s3_reselect(desktop_t *desktop) { (void)desktop; }
/* As desktop.c. */
bool s3_launched(desktop_t *desktop, int answer)
{
    ++launches;
    desktop->refused = 0;
    desktop->view = answer == S3_APPS_READY ? APPS : answer == S3_APPS_WAIT ? OPENING
                  : answer == S3_APP_ASKS ? ASKING : answer == S3_APP_ALLOWS ? ALLOWING : HOME;
    if (desktop->view == HOME)
        desktop->refused = answer;
    return desktop->view != HOME;
}
void s3_prepare_scene(const gfx_scene_t *next) { scene = next; }
bool s3_consent_due(const os_app_t *app, const os_package_t *p, bool *official, int64_t now)
{
    (void)app, (void)now;
    /* The page about its servers. The gate knows nothing of the owner's word. */
    verdict = *official = of(p)->official;
    return servers;
}
void s3_account_cover(gfx_surface_t *s) { (void)s; }
void s3_notice_focus(const char *id) { (void)id; }
void s3_ir_close(void) {}
void s3_hid_close(void) {}
void s3_vault_close(void) {}
void s3_pcm_close(void) {}
void s3_notes_close(void) {}
void s3_play_forget(void) {}
uint32_t s3_apps_data_room(uint32_t *longest) { return *longest = 0; }
bool s3_apps_data_start(uint32_t size) { (void)size; return false; }
const void *s3_apps_data_add(const void *bytes, uint32_t n) { (void)bytes, (void)n; return NULL; }
void s3_apps_data_end(void) {}
void connect_end_app(void) {}
void chat_end_app(void) {}
void play_end_app(void) {}
void svc_room_lend(void *base, size_t size) { (void)base, (void)size; }
bool svc_room_recall(void) { return true; }
void *svc_room_scratch(size_t size) { (void)size; return NULL; }
void svc_room_return(void *lease) { (void)lease; }
bool direct_app(const char *id) { (void)id; return false; }
size_t rules_section(const char *section, size_t size) { (void)section, (void)size; return 0; }
bool os_time(os_time_t *time)
{
    *time = (os_time_t){.year = 2026, .month = 12, .day = 29, .hour = 12};
    return true;
}

/* ---- Help ---- */

static _Alignas(4) uint8_t scratch[S3_STORE_SCRATCH];

static void build(build_t *b, const char *id, const char *name, const char *version, uint8_t sha)
{
    memset(b, 0, sizeof *b);
    b->package.header = sizeof b->package;
    b->package.size = 1000u + sha;
    snprintf(b->package.id, sizeof b->package.id, "%s", id);
    snprintf(b->package.name, sizeof b->package.name, "%s", name);
    snprintf(b->package.version, sizeof b->package.version, "%s", version);
    for (unsigned i = 0; i < SHA; ++i)
        b->sha256[i] = (uint8_t)(sha + 7 * i);
    b->there = true;
}

/* An empty store with the switch on, and one app from outside on the card. */
static void fresh(void)
{
    s3_app_close();
    s3_files_release();
    memset(disk, 0xff, sizeof disk);
    reset_io();
    CHECK(s3_store_mount(scratch, sizeof scratch));
    files_fixture(true);
    memset(flash, 0, sizeof flash);
    build(&card, "tetris", "Tetris", "1.0.0", 0x3c);
    room = true;
    stuck = moved = portal = false;
    copies = hashed = removed = servers = launches = homes = yields = opens = app_keys = 0;
    before = 0;
    titled = false;
    given = &small_app;
    opened = NULL;
    arena.turns = 0;
    arena.refuse = false;
    d = (desktop_t){.battery = 80, .now = 1000000, .selection = APPS};
    CHECK(permit_switch(true));
}

/* The picture of the next pass, as runtime.c and prepare() have it. */
static void look(void)
{
    d.now += 20000;
    d.next_draw = INT64_MAX;
    s3_sideload_render(&d);
}

/* As s3_launch in desktop.c. */
static void launch(void)
{
    s3_launched(&d, s3_app_open(moved, d.now));
    if (d.view == ALLOWING)
        s3_sideload_answers(&d);
}

/* The same until the owner can answer. */
static void asks(void)
{
    launch();
    CHECK(d.view == ALLOWING && page()->shows == ASKS);
    look();
    CHECK_EQ(d.next_draw, d.now); /* Once more at once. */
    look();
    CHECK_EQ(d.next_draw, INT64_MAX);
}

static bool press(int code)
{
    d.now += HOLD;
    CHECK_EQ(d.view, ALLOWING);
    return s3_sideload_key(&d, &(os_key_t){.code = (uint16_t)code, .kind = OS_PRESS});
}

static size_t record(uint8_t out[1024])
{
    memset(out, 0, 1024);
    return s3_app_load(S3_SYSTEM_ID, S3_PERMIT_KEY, out, 1024);
}

static unsigned allowed(void)
{
    uint8_t sha[SHA];
    unsigned n = 0;
    while (permit_at(n, sha))
        ++n;
    return n;
}

static void store_fails(void)
{
    CHECK(s3_store_flush());
    CHECK(!s3_store_mount(NULL, 0) && s3_storage() == S3_FAILED);
}

/* ---- The question ---- */

static void answers(void)
{
    /* The switch off, and an id that is not free: no page. */
    fresh();
    CHECK(permit_switch(false));
    launch();
    CHECK(d.view == HOME && d.refused == S3_APPS_OFF && !copies && !opens);
    fresh();
    build(&card, "mail", "Mail", "9.0.0", 1);
    launch();
    CHECK(d.view == HOME && d.refused == S3_APPS_RESERVED && !copies);

    /* Allowed, now and from then on. The app is never an official one. */
    for (int hosts = 0; hosts < 2; ++hosts) {
        fresh();
        servers = (unsigned)hosts;
        asks();
        CHECK(!strcmp(page()->name, "Tetris") && !strcmp(page()->id, "tetris") && !strcmp(page()->version, "1.0.0"));
        CHECK(!page()->replaces && !page()->flash && !copies && !allowed());
        verdict = true;
        CHECK(press(S3_KEY_ENTER) && copies == 1 && permit_has(card.sha256) && allowed() == 1);
        CHECK(d.view == (hosts ? ASKING : APPS) && opens == !hosts && !verdict);
        s3_app_close();
        d.view = HOME;
        CHECK(s3_store_flush() && s3_store_mount(scratch, sizeof scratch));
        card.there = false; /* Without the card too. */
        launch();
        CHECK(d.view == (hosts ? ASKING : APPS) && copies == 1);
        s3_app_close();
        CHECK(permit_switch(false));
        launch();
        CHECK(d.view == HOME && d.refused == S3_APPS_OFF);
        /* Another build asks again. */
        CHECK(permit_switch(true));
        build(&card, "tetris", "Tetris", "1.0.0", 0x3d);
        launch();
        CHECK(d.view == ALLOWING && page()->replaces && page()->flash);
    }

    /* Declined: home, on the row it came from, and nothing was written. */
    static uint8_t was[1024], is[1024];
    fresh();
    size_t size = record(was);
    asks();
    launches = 0;
    CHECK(press(S3_KEY_ESC) && d.view == HOME && !launches && !copies && !opens && !homes);
    CHECK(record(is) == size && !memcmp(was, is, sizeof was));
    /* The app may be at another place meanwhile. */
    asks();
    moved = true;
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && opens == 1);
    s3_app_close();
    /* And gone. */
    fresh();
    asks();
    card.there = false;
    CHECK(press(S3_KEY_ENTER) && d.view == HOME && d.refused == S3_APPS_GONE && !opens);
}

static void keys(void)
{
    static uint8_t was[1024], is[1024];
    fresh();
    size_t size = record(was);
    /* The Enter of the launcher, held or pressed again while the card was
     * read, however late that comes. */
    launch();
    d.now += 5000000;
    const os_key_t enter = {.code = S3_KEY_ENTER, .kind = OS_PRESS}, held = {.code = S3_KEY_ENTER, .kind = OS_REPEAT},
                   up = {.code = S3_KEY_ENTER, .kind = OS_RELEASE};
    CHECK(!s3_sideload_key(&d, &enter));
    look();
    d.now += 5000000;
    CHECK(!s3_sideload_key(&d, &enter));
    look();
    CHECK(!s3_sideload_key(&d, &enter));
    d.now += HOLD - 1;
    CHECK(!s3_sideload_key(&d, &enter));
    d.now += 5000000;
    CHECK(!s3_sideload_key(&d, &held) && !s3_sideload_key(&d, &up));
    static const int others[] = {S3_KEY_UP, S3_KEY_DOWN, S3_KEY_LEFT, S3_KEY_RIGHT, S3_KEY_TAB, S3_KEY_BACKSPACE, ' ', 'y'};
    for (unsigned i = 0; i < sizeof others / sizeof *others; ++i)
        CHECK(!press(others[i]));
    CHECK(d.view == ALLOWING && !opens && !copies && !homes);
    /* G0 goes home from every page, at any moment. */
    CHECK(s3_sideload_key(&d, &(os_key_t){.code = GO_HOME, .kind = OS_PRESS}) && d.view == HOME && homes == 1);
    CHECK(record(is) == size && !memcmp(was, is, sizeof was) && !copies);
    launch();
    CHECK(s3_sideload_key(&d, &(os_key_t){.code = GO_HOME, .kind = OS_PRESS}) && d.view == HOME && homes == 2);
    /* Esc needs no wait. */
    launch();
    CHECK(s3_sideload_key(&d, &(os_key_t){.code = S3_KEY_ESC, .kind = OS_PRESS}) && d.view == HOME);
}

static void versions(void)
{
    /* Esc opens the one in flash, and the card's file asks again. */
    static uint8_t was[1024], is[1024];
    uint8_t old[SHA];
    for (int official = 0; official < 2; ++official) {
        fresh();
        build(&flash[0], "tetris", "Tetris", "0.9.0", 0x11);
        memcpy(old, flash[0].sha256, SHA);
        flash[0].official = official;
        CHECK(official || permit_add(old, NULL));
        size_t size = record(was);
        asks();
        CHECK(page()->replaces && page()->flash && !strcmp(page()->old, "0.9.0"));
        CHECK(press(S3_KEY_ESC) && d.view == APPS && !memcmp(opened, old, SHA) && !copies);
        CHECK(record(is) == size && !memcmp(was, is, sizeof was));
        CHECK_EQ(verdict, official);
        s3_app_close();
        /* Enter puts the new build in its place, on the list too. */
        asks();
        CHECK(press(S3_KEY_ENTER) && d.view == APPS && !memcmp(opened, card.sha256, SHA) && copies == 1 && !verdict);
        CHECK(permit_has(card.sha256) && !permit_has(old) && allowed() == 1);
        s3_app_close();
    }
    /* One in flash that may not start is not offered. */
    fresh();
    build(&flash[0], "tetris", "Tetris", "0.9.0", 0x11);
    asks();
    CHECK(page()->replaces && !page()->flash);
    CHECK(press(S3_KEY_ESC) && d.view == HOME && !opens);
    /* Neither does it get a permit when there is no room for the new one. */
    room = false;
    asks();
    CHECK(press(S3_KEY_ENTER) && d.view == HOME && d.refused == S3_APPS_FULL && !allowed());

    /* No room: the list is as it was, and the old one still opens. */
    fresh();
    build(&flash[0], "tetris", "Tetris", "0.9.0", 0x11);
    CHECK(permit_add(flash[0].sha256, NULL));
    room = false;
    asks();
    CHECK(press(S3_KEY_ENTER) && d.view == HOME && d.refused == S3_APPS_FULL && !opens && !copies);
    CHECK(permit_has(flash[0].sha256) && !permit_has(card.sha256) && allowed() == 1);
    asks();
    CHECK(press(S3_KEY_ESC) && d.view == APPS);
    s3_app_close();
    /* The card went out at the question. */
    asks();
    card.there = false;
    model.disconnected = true;
    CHECK(press(S3_KEY_ENTER) && d.view == HOME && d.refused == S3_APPS_NO_CARD);
    CHECK(permit_has(flash[0].sha256) && !permit_has(card.sha256) && allowed() == 1);
    model.disconnected = false;
    card.there = true;

    /* The file changed behind the page: its question comes, with a new wait. */
    room = true;
    asks();
    before = 1;
    CHECK(press(S3_KEY_ENTER) && d.view == ALLOWING && !opens - 1 && !copies);
    CHECK(!memcmp(page()->sha256, card.sha256, SHA) && !page()->seen);
    CHECK(!permit_has(card.sha256));
    /* The build in flash keeps its permit until its successor is there. */
    CHECK(permit_has(flash[0].sha256) && allowed() == 1);
    look();
    look();
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && !memcmp(opened, card.sha256, SHA));
    CHECK(permit_has(card.sha256) && allowed() == 1);
}

/* A build that did not get to flash leaves no trace on the list. */
static void undone(void)
{
    static uint8_t was[1024], is[1024];
    /* No room, and the version before is official: it does not open by itself. */
    fresh();
    build(&flash[0], "tetris", "Tetris", "0.9.0", 0x11);
    flash[0].official = true;
    room = false;
    asks();
    size_t size = record(was);
    CHECK(press(S3_KEY_ENTER) && d.view == HOME && d.refused == S3_APPS_FULL && !opens && !copies);
    CHECK(record(is) == size && !memcmp(was, is, sizeof was) && !allowed());
    /* No room and no version before. */
    flash[0].there = false;
    asks();
    CHECK(press(S3_KEY_ENTER) && d.view == HOME && d.refused == S3_APPS_FULL && !allowed());

    /* A full list: the one that went for the new build comes back. */
    fresh();
    uint8_t sha[SHA] = {0}, first[SHA];
    for (unsigned i = 0; i < PERMIT_MAX; ++i) {
        sha[0] = (uint8_t)(i + 1);
        CHECK(permit_add(sha, NULL));
    }
    CHECK(permit_at(PERMIT_MAX - 1, first) && first[0] == 1);
    room = false;
    asks();
    CHECK(press(S3_KEY_ENTER) && d.refused == S3_APPS_FULL && !permit_has(card.sha256));
    CHECK(permit_has(first) && allowed() == PERMIT_MAX);
    /* With room it goes for good. */
    room = true;
    CHECK(permit_at(PERMIT_MAX - 1, first));
    asks();
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && !memcmp(opened, card.sha256, SHA));
    CHECK(permit_has(card.sha256) && !permit_has(first) && allowed() == PERMIT_MAX);
    s3_app_close();

    /* The file went from the card, or the card itself, and flash has none. */
    for (int out = 0; out < 2; ++out) {
        fresh();
        asks();
        card.there = false;
        model.disconnected = out;
        CHECK(press(S3_KEY_ENTER) && d.view == HOME && d.refused && !opens && !allowed());
        model.disconnected = false;
    }
}

static void troubles(void)
{
    /* The store fails at the answer: the page says so, and nothing opens. */
    fresh();
    asks();
    store_fails();
    launches = 0;
    CHECK(press(S3_KEY_ENTER) && d.view == ALLOWING && page()->failed && !launches && !copies && !opens);
    d.now -= 1;
    CHECK(!s3_sideload_key(&d, &(os_key_t){.code = S3_KEY_ENTER, .kind = OS_PRESS}));
    CHECK(press(S3_KEY_ESC) && d.view == HOME);
    /* The same with a value that nobody can read, which stays as it is. */
    static uint8_t bad[34] = {1, 2, 3}, is[1024];
    fresh();
    asks();
    CHECK(s3_app_save(S3_SYSTEM_ID, S3_PERMIT_KEY, bad, sizeof bad));
    CHECK(press(S3_KEY_ENTER) && page()->failed && !opens);
    CHECK(record(is) == sizeof bad && !memcmp(bad, is, sizeof bad));
    CHECK(press(S3_KEY_ESC));
    launch();
    CHECK(d.view == HOME && d.refused == S3_APPS_OFF);

    /* The card is lent to the computer: before the page, at it, and Esc. */
    fresh();
    build(&flash[0], "tetris", "Tetris", "0.9.0", 0x11);
    CHECK(permit_add(flash[0].sha256, NULL));
    asks();
    s3_files_release();
    CHECK(blocks_lend(true) && press(S3_KEY_ENTER));
    CHECK(d.view == HOME && d.refused == S3_APPS_NO_CARD && !opens);
    CHECK(permit_has(flash[0].sha256) && !permit_has(card.sha256));
    launch();
    CHECK(d.view == HOME && d.refused == S3_APPS_NO_CARD);
    CHECK(blocks_lend(false));
    asks();
    s3_files_release();
    CHECK(blocks_lend(true) && press(S3_KEY_ESC) && d.view == HOME && d.refused == S3_APPS_NO_CARD);
    CHECK(blocks_lend(false));

    /* A large app waits for its memory, as after every other page. */
    fresh();
    given = &large_app;
    arena.turns = 2;
    asks();
    CHECK(press(S3_KEY_ENTER) && d.view == OPENING && !opens && copies == 1);
    CHECK(!page() && !s3_sideload_list(&d));
    int answer;
    while ((answer = s3_app_opening(d.now += 10000)) == S3_APPS_WAIT) {
    }
    CHECK(answer == S3_APPS_READY && opens == 1);
    s3_app_close();
    /* The Portal over USB has that memory. The permit stays. */
    fresh();
    given = &large_app;
    portal = true;
    asks();
    CHECK(press(S3_KEY_ENTER) && d.view == HOME && d.refused == S3_APPS_PORTAL && permit_has(card.sha256));
}

/* ---- The list ---- */

static const char *row_name(unsigned i)
{
    const list_t *l = list();
    return l->package[i] ? l->package[i]->name : "";
}

/* Without the question every start goes as after Enter. */
static void quiet(void)
{
    static uint8_t was[1024], is[1024];
    /* On the list like any other, so it starts without it too once it is there. */
    for (int hosts = 0; hosts < 2; ++hosts) {
        fresh();
        CHECK(permit_ask(false));
        servers = (unsigned)hosts;
        verdict = true;
        launch();
        CHECK(d.view == (hosts ? ASKING : APPS) && copies == 1 && permit_has(card.sha256) && allowed() == 1 && !verdict);
        s3_app_close();
        CHECK(permit_ask(true));
        launch();
        CHECK(d.view == (hosts ? ASKING : APPS) && copies == 1);
        s3_app_close();
    }
    /* A large app waits for its memory as ever. */
    fresh();
    CHECK(permit_ask(false));
    given = &large_app;
    arena.turns = 2;
    launch();
    CHECK(d.view == OPENING && allowed() == 1);
    s3_app_close();

    /* The switch and the names of official apps come first. */
    fresh();
    CHECK(permit_ask(false) && permit_switch(false));
    launch();
    CHECK(d.view == HOME && d.refused == S3_APPS_OFF && !copies && !allowed());
    fresh();
    CHECK(permit_ask(false));
    build(&card, "mail", "Mail", "9.0.0", 1);
    launch();
    CHECK(d.view == HOME && d.refused == S3_APPS_RESERVED && !copies && !allowed());

    /* A whole build in flash that nobody allowed, and one that takes the place of another. */
    fresh();
    CHECK(permit_ask(false));
    card.there = false;
    titled = true;
    build(&flash[0], "tetris", "Tetris", "0.9.0", 0x11);
    launch();
    CHECK(d.view == APPS && !memcmp(opened, flash[0].sha256, SHA) && permit_has(flash[0].sha256) && allowed() == 1);
    s3_app_close();
    card.there = true;
    launch();
    CHECK(d.view == APPS && copies == 1 && !memcmp(opened, card.sha256, SHA) && permit_has(card.sha256) && allowed() == 1);
    s3_app_close();

    /* In place of an official one it still asks, until that one has gone. */
    fresh();
    CHECK(permit_ask(false));
    build(&flash[0], "tetris", "Tetris", "0.9.0", 0x11);
    flash[0].official = titled = true;
    asks();
    CHECK(!allowed() && !copies && press(S3_KEY_ESC) && d.view == APPS && !memcmp(opened, flash[0].sha256, SHA));
    s3_app_close();
    asks();
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && copies == 1 && permit_has(card.sha256) && !permit_asks());
    s3_app_close();
    card.sha256[0] ^= 1;
    launch();
    CHECK(d.view == APPS && copies == 2 && !memcmp(opened, card.sha256, SHA) && allowed() == 1);
    s3_app_close();

    /* No room: the one before opens, and the list is as it was. */
    fresh();
    CHECK(permit_ask(false));
    build(&flash[0], "tetris", "Tetris", "0.9.0", 0x11);
    CHECK(permit_add(flash[0].sha256, NULL));
    room = false;
    size_t size = record(was);
    for (int i = 0; i < 2; ++i) {
        launches = 0;
        launch();
        CHECK(d.view == APPS && !memcmp(opened, flash[0].sha256, SHA) && !copies && !d.refused);
        CHECK(launches == 2 && record(is) == size && !memcmp(was, is, sizeof was));
        s3_app_close();
    }
    /* After Enter it does not: the owner chose the new one. */
    CHECK(permit_ask(true));
    asks();
    CHECK(press(S3_KEY_ENTER) && d.view == HOME && d.refused == S3_APPS_FULL);
    /* No room and none before. */
    fresh();
    CHECK(permit_ask(false));
    room = false;
    launch();
    CHECK(d.view == HOME && d.refused == S3_APPS_FULL && !allowed() && !opens);

    /* A file that changes on the way: what is there now gets the page. */
    fresh();
    CHECK(permit_ask(false));
    before = 2;
    launch();
    CHECK(d.view == ALLOWING && page()->shows == ASKS && !page()->failed && !allowed() && !copies);
    CHECK(!memcmp(page()->sha256, card.sha256, SHA));
    look(), look();
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && permit_has(card.sha256));
    s3_app_close();

    /* The list cannot be saved: the page says so, and Enter tries again. */
    fresh();
    CHECK(permit_ask(false));
    static uint8_t fill[1024];
    char id[] = "fill-a";
    for (; s3_store_free() > 1100; ++id[5])
        CHECK(s3_app_save(id, "x", fill, sizeof fill));
    CHECK(s3_app_save("rest", "x", fill, s3_store_free() - 34 - 20));
    launch();
    CHECK(d.view == ALLOWING && page()->shows == ASKS && page()->failed && !copies && !allowed());
    CHECK(s3_app_save("rest", "x", fill, 0));
    look(), look();
    CHECK(press(S3_KEY_ENTER) && d.view == APPS && permit_has(card.sha256));
    s3_app_close();
}

static void some(void)
{
    static const struct { const char *id, *name, *version; } apps[] = {
        {"tetris", "Tetris", "0.9.0"}, {"notes-2", "Better Notes", "2.1.0"}, {"maze", "Maze", "1.0.12"},
        {"calc", "Official", "1.0.0"}, {"stranger", "Stranger", "1.0.0"},
    };
    for (unsigned i = 0; i < 5; ++i)
        build(&flash[i], apps[i].id, apps[i].name, apps[i].version, (uint8_t)(0x20 + 0x11 * i));
    flash[3].official = true;
    uint8_t gone[2][SHA];
    memset(gone[0], 0xa7, SHA);
    memset(gone[1], 0x5e, SHA);
    CHECK(permit_add(gone[0], NULL) && permit_add(flash[0].sha256, NULL) && permit_add(gone[1], NULL) &&
          permit_add(flash[1].sha256, NULL) && permit_add(flash[2].sha256, NULL) && permit_add(flash[3].sha256, NULL));
}

static void listing(void)
{
    fresh();
    /* Nothing allowed: one row, and no package is read. */
    build(&flash[0], "tetris", "Tetris", "0.9.0", 0x11);
    CHECK(s3_sideload_listed() && s3_sideload_list(&d) && d.view == ALLOWING && !list()->rows && !hashed && list()->on);
    look();
    CHECK(!press(S3_KEY_UP) && !press('x') && !press(S3_KEY_RIGHT) && press(S3_KEY_DOWN) && !press(S3_KEY_DOWN));
    CHECK(press(S3_KEY_ESC) && d.view == HOME && !homes);
    /* The switch alone while it is off. */
    CHECK(permit_switch(false) && s3_sideload_list(&d) && !press(S3_KEY_UP) && !press(S3_KEY_DOWN) && press(S3_KEY_ESC));
    CHECK(permit_switch(true));

    some();
    CHECK(s3_sideload_list(&d) && list()->rows == 5 && hashed == 5);
    CHECK(!strcmp(row_name(0), "Better Notes") && !strcmp(row_name(1), "Maze") && !strcmp(row_name(2), "Tetris"));
    /* Then what is not in flash, the newest first. */
    CHECK(!*row_name(3) && list()->sha256[list()->build[3]][0] == 0x5e);
    CHECK(!*row_name(4) && list()->sha256[list()->build[4]][0] == 0xa7);
    for (int i = 1; i <= 6; ++i) {
        CHECK(press(S3_KEY_DOWN) && list()->selected == i);
        look();
        CHECK_EQ(list()->top, i < 3 ? 0 : i < 5 ? i - 2 : 3);
    }
    CHECK(!press(S3_KEY_DOWN));
    CHECK(press(GO_HOME) && d.view == HOME && homes == 1);

    /* The most that the list holds, all in flash. */
    fresh();
    for (unsigned i = 0; i < PERMIT_MAX; ++i) {
        char id[16];
        snprintf(id, sizeof id, "app-%02u", i);
        build(&flash[i], id, id, "1.0.0", (uint8_t)(i + 1));
        CHECK(permit_add(flash[i].sha256, NULL));
    }
    CHECK(s3_sideload_list(&d) && list()->rows == PERMIT_MAX && press(S3_KEY_DOWN));
    for (unsigned i = 0; i < PERMIT_MAX; ++i) {
        CHECK(!strcmp(row_name(i), flash[i].package.id) && press(S3_KEY_DOWN));
        look();
    }
    CHECK(!press(S3_KEY_DOWN) && press(S3_KEY_ESC));

    /* Not while the card is lent or an app is open. */
    s3_files_release();
    CHECK(blocks_lend(true) && !s3_sideload_list(&d) && d.view == HOME && blocks_lend(false));
    card = flash[0];
    launch();
    CHECK(d.view == APPS && !s3_sideload_list(&d));
    s3_app_close();
}

static void switching(void)
{
    fresh();
    some();
    unsigned builds = allowed();
    CHECK(s3_sideload_list(&d));
    /* Off at once, and the builds stay in the list. */
    CHECK(press(S3_KEY_ENTER) && !list()->dialog && !list()->on && !permit_on() && allowed() == builds && list()->rows == 5);
    look();
    /* On asks, and only the second choice does it. */
    CHECK(press(S3_KEY_ENTER) && list()->dialog == TURNS_ON && !list()->choice && !permit_on());
    look();
    CHECK(!press(S3_KEY_DOWN) && !press(S3_KEY_LEFT) && !press('y'));
    CHECK(!s3_sideload_key(&d, &(os_key_t){.code = S3_KEY_ENTER, .kind = OS_REPEAT}));
    CHECK(press(S3_KEY_ENTER) && !list()->dialog && !permit_on() && d.view == ALLOWING);
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_RIGHT) && !press(S3_KEY_RIGHT) && press(S3_KEY_ESC) && !permit_on());
    CHECK(press(S3_KEY_ENTER) && !list()->choice && press(S3_KEY_RIGHT) && press(S3_KEY_LEFT) && press(S3_KEY_ENTER) && !permit_on());
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER) && !list()->dialog && list()->on && permit_on());
    CHECK_EQ(allowed(), builds);
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_ENTER) && press(GO_HOME) && d.view == HOME && homes == 1 && !permit_on());

    /* A store that fails, either way. */
    CHECK(permit_switch(true) && s3_sideload_list(&d));
    store_fails();
    CHECK(press(S3_KEY_ENTER) && list()->dialog == UNSAVED);
    CHECK(!press(S3_KEY_RIGHT) && press(S3_KEY_ENTER) && !list()->dialog && !list()->on);
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER) && list()->dialog == UNSAVED && !list()->on);
    CHECK(press(S3_KEY_ESC) && !list()->dialog && press(S3_KEY_ESC) && d.view == HOME);
    /* An unreadable value is off and empty, and is not written over. */
    static uint8_t bad[34] = {1, 2, 3}, is[1024];
    fresh();
    some();
    CHECK(s3_app_save(S3_SYSTEM_ID, S3_PERMIT_KEY, bad, sizeof bad) && s3_sideload_list(&d));
    CHECK(!list()->on && !list()->rows && press(S3_KEY_ENTER) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER));
    CHECK(list()->dialog == UNSAVED && record(is) == sizeof bad && !memcmp(bad, is, sizeof bad));
}

/* The row for the question. */
static void asking(void)
{
    fresh();
    some();
    unsigned builds = allowed();
    CHECK(s3_sideload_list(&d) && list()->asks && press(S3_KEY_DOWN));
    look();
    /* Off needs a word first, and only the second choice does it. */
    CHECK(press(S3_KEY_ENTER) && list()->dialog == STOPS && !list()->choice && permit_asks());
    look();
    CHECK(!press(S3_KEY_DOWN) && !press(S3_KEY_LEFT));
    CHECK(press(S3_KEY_ENTER) && !list()->dialog && list()->asks && permit_asks() && d.view == ALLOWING);
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_RIGHT) && press(S3_KEY_ESC) && !list()->dialog && permit_asks());
    CHECK(press(S3_KEY_ENTER) && !list()->choice && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER));
    CHECK(!list()->dialog && !list()->asks && list()->on && !permit_asks() && permit_on() && list()->selected == 1);
    look();
    CHECK(list()->rows == 5 && allowed() == builds);
    /* On at once. */
    CHECK(press(S3_KEY_ENTER) && !list()->dialog && list()->asks && permit_asks() && allowed() == builds);
    /* The switch takes the row away, and brings it back on. */
    CHECK(permit_ask(false) && s3_sideload_list(&d) && !list()->asks && press(S3_KEY_ENTER) && !list()->on);
    look();
    CHECK(press(S3_KEY_DOWN) && press(S3_KEY_ENTER) && page()->shows == ONE && !strcmp(page()->name, "Better Notes"));
    CHECK(press(S3_KEY_ESC) && press(S3_KEY_UP) && press(S3_KEY_ENTER) && press(S3_KEY_RIGHT) && press(S3_KEY_ENTER));
    CHECK(list()->on && list()->asks && permit_asks());

    /* A store that fails, either way. */
    CHECK(press(S3_KEY_DOWN) && press(S3_KEY_ENTER) && press(S3_KEY_RIGHT));
    store_fails();
    CHECK(press(S3_KEY_ENTER) && list()->dialog == UNSAVED && press(S3_KEY_ENTER) && !list()->dialog && list()->asks);
    fresh();
    CHECK(permit_ask(false) && s3_sideload_list(&d) && press(S3_KEY_DOWN));
    store_fails();
    CHECK(press(S3_KEY_ENTER) && list()->dialog == UNSAVED && press(S3_KEY_ESC) && !list()->dialog);
    look();
}

static void removing(void)
{
    uint8_t sha[SHA];
    fresh();
    some();
    unsigned builds = allowed();
    memcpy(sha, flash[2].sha256, SHA);
    char id[16];
    memcpy(id, flash[2].package.id, sizeof id);
    CHECK(s3_sideload_list(&d) && press(S3_KEY_DOWN) && press(S3_KEY_DOWN) && press(S3_KEY_DOWN) && press(S3_KEY_ENTER));
    CHECK(page()->shows == ONE && !strcmp(page()->name, "Maze") && !strcmp(page()->version, "1.0.12"));
    /* The Enter that opened the page is not one for it. */
    const os_key_t enter = {.code = S3_KEY_ENTER, .kind = OS_PRESS};
    d.now += HOLD - 1;
    CHECK(!s3_sideload_key(&d, &enter) && !press(S3_KEY_DOWN) && !press(S3_KEY_RIGHT) && !removed);
    CHECK(press(S3_KEY_ESC) && page()->shows == LIST && list()->selected == 3 && allowed() == builds);
    /* Out of flash and off the list. */
    CHECK(press(S3_KEY_ENTER) && press(S3_KEY_ENTER) && removed == 1 && yields && !flash[2].there);
    CHECK(!strcmp(silenced, id)); /* Its reminders with it. */
    CHECK(!permit_has(sha) && allowed() == builds - 1 && page()->shows == LIST && list()->rows == 4);
    CHECK(list()->selected == 3 && !strcmp(row_name(1), "Tetris"));
    /* One that is not in flash. The last row goes, and the one before is chosen. */
    CHECK(press(S3_KEY_DOWN) && press(S3_KEY_DOWN) && press(S3_KEY_ENTER) && !strcmp(page()->name, s3_text(TEXT_CARD_OUT_GONE)));
    CHECK(!*page()->version && press(S3_KEY_ENTER) && removed == 1 && allowed() == builds - 2 && list()->rows == 3);
    CHECK_EQ(list()->selected, 4);

    /* Flash does not let it go: it stays allowed, and the page says so. */
    CHECK(press(S3_KEY_UP) && press(S3_KEY_UP) && press(S3_KEY_ENTER) && !strcmp(page()->name, "Better Notes"));
    stuck = true;
    *silenced = 0;
    CHECK(press(S3_KEY_ENTER) && page()->shows == ONE && page()->failed && permit_has(flash[1].sha256));
    stuck = false;
    /* Another build of it is there by now: only the permit goes. */
    memcpy(sha, flash[1].sha256, SHA);
    flash[1].sha256[5] ^= 1;
    removed = 0;
    CHECK(press(S3_KEY_ENTER) && page()->shows == LIST && !removed && flash[1].there && !permit_has(sha));
    CHECK(!*silenced);
    /* The list does not take it: gone from flash, and the page stays. */
    CHECK(press(GO_HOME) && s3_sideload_list(&d) && press(S3_KEY_DOWN) && press(S3_KEY_DOWN) && press(S3_KEY_ENTER));
    CHECK(!strcmp(page()->name, "Tetris"));
    store_fails();
    CHECK(press(S3_KEY_ENTER) && page()->shows == ONE && page()->failed);
    CHECK(press(GO_HOME) && d.view == HOME);
}

/* ---- The pictures ---- */

static void picture(const char *name)
{
    static uint16_t frame[GFX_W * GFX_H];
    char full[40], path[64];
    look();
    snprintf(full, sizeof full, "outside-%s-%s", name, s3_preferences()->language);
    if (page()->shows == LIST) {
        approve(full, scene);
        return;
    }
    gfx_surface_t s;
    gfx_surface_init(&s, frame, GFX_W, GFX_H, GFX_RGB565);
    s3_sideload_draw(&s);
    for (int y = 0; y < GFX_H; ++y)
        for (int x = 0; x < GFX_W; ++x)
            if (frame[y * GFX_W + x] && (x < LEFT - 1 || x > RIGHT || y < 5)) {
                printf("%s: ink at (%d, %d)\n", full, x, y);
                ++test_failures;
                return;
            }
    snprintf(path, sizeof path, "tests/screens/%s.png", full);
    test_failures += !picture_same(path, frame, GFX_W, GFX_H);
}

static int wide(const gfx_font_t *font, text_t text)
{
    return gfx_text_width(font, s3_text(text), strlen(s3_text(text)), 0);
}

/* The lines of a dialog under a short title, as ui/dialog.h breaks them. */
static int lines(text_t text)
{
    const char *p = s3_text(text), *end = p + strlen(p);
    int count = 0;
    while (p < end) {
        size_t n = gfx_text_fit(UI_FONT_VALUE, p, (size_t)(end - p), 0, 160);
        if (p + n < end) {
            size_t k = n;
            while (k && p[k] != ' ')
                --k;
            CHECK(k); /* A word is wider than the line. */
            n = k ? k : n;
        }
        for (p += n; p < end && *p == ' ';)
            ++p;
        ++count;
    }
    return count;
}

/* A dialog of the home screen with the reason, as shell_refuse has it. */
static void reason(const char *name, text_t why)
{
    static gfx_scene_t alone;
    static _Alignas(16) uint8_t white[GFX_W * GFX_ROWS / 2];
    char full[40];
    gfx_surface_t s;
    memset(white, 0, sizeof white);
    gfx_surface_init(&s, white, GFX_W, GFX_H, GFX_WHITE4);
    ui_dialog(&s, &(ui_dialog_t){.title = "Tetris", .body = s3_text(why), .choices = {"OK"}});
    alone = (gfx_scene_t){.white = white};
    snprintf(full, sizeof full, "outside-%s-%s", name, s3_preferences()->language);
    approve(full, &alone);
}

static void fits(void)
{
    static const text_t full[] = {TEXT_CARD_OUT_FROM, TEXT_CARD_OUT_VERSION, TEXT_CARD_OUT_UPDATE, TEXT_CARD_OUT_ACCESS, TEXT_CARD_OUT_TRUST, TEXT_CARD_OUT_BUILD,
                                  TEXT_CARD_OUT_ALLOWED, TEXT_CARD_OUT_REMOVE_1, TEXT_CARD_OUT_REMOVE_2, TEXT_CARD_NET_UNSAVED};
    const int most = RIGHT - LEFT;
    for (unsigned i = 0; i < sizeof full / sizeof *full; ++i)
        CHECK(wide(SMALL, full[i]) <= most);
    CHECK(wide(SMALL, TEXT_CARD_OUT_NO) + wide(SMALL, TEXT_CARD_ASK_YES) + 8 <= most);
    CHECK(wide(SMALL, TEXT_CARD_OUT_OLD) + wide(SMALL, TEXT_CARD_ASK_YES) + 8 <= most);
    CHECK(wide(SMALL, TEXT_BACK) + wide(SMALL, TEXT_CARD_OUT_REMOVE) + 8 <= most);
    CHECK(wide(SMALL, TEXT_CARD_OUT_REPLACES) + width(" 0.1.0-alpha.99") <= most);
    /* In list.c and dialog.c: the title, a row beside its switch or eight
     * digits, a dialog's title, buttons and three lines. */
    CHECK(wide(UI_FONT_TITLE, TEXT_CARD_OUT) <= 180);
    CHECK(wide(UI_FONT_ROW_FOCUS, TEXT_CARD_OUT_SWITCH) <= 225 - 18 - 8 - 24);
    CHECK(wide(UI_FONT_ROW_FOCUS, TEXT_CARD_OUT_ASK) <= 225 - 18 - 8 - 24);
    CHECK(wide(UI_FONT_ROW_FOCUS, TEXT_CARD_OUT_GONE) + gfx_text_width(UI_FONT_VALUE, "dddddddd", 8, 0) <= 225 - 18 - 8);
    CHECK(wide(UI_FONT_APP, TEXT_CARD_OUT_SWITCH_ASK) <= 162 && wide(UI_FONT_APP, TEXT_CARD_OUT_SWITCH) <= 162);
    CHECK(wide(UI_FONT_VALUE_STRONG, TEXT_CARD_OUT_NOT_NOW) <= 70 && wide(UI_FONT_VALUE_STRONG, TEXT_CARD_OUT_TURN_ON) <= 70);
    CHECK(wide(UI_FONT_APP, TEXT_CARD_OUT_QUIET) <= 162 && wide(UI_FONT_APP, TEXT_CARD_OUT) <= 162);
    CHECK(wide(UI_FONT_VALUE_STRONG, TEXT_CARD_OUT_TURN_OFF) <= 70 && lines(TEXT_CARD_OUT_QUIET_WARNING) <= 3);
    CHECK(lines(TEXT_CARD_OUT_WARNING) <= 3 && lines(TEXT_CARD_NET_UNSAVED) <= 3);
    CHECK(lines(TEXT_CARD_OUT_OFF) <= 3 && lines(TEXT_CARD_OUT_RESERVED) <= 3 && lines(TEXT_CARD_OUT_UNLISTED) <= 3);
}

static void pictures(void)
{
    for (int i = 0; i < TEXT_LANGUAGES; ++i) {
        fresh();
        fits();
        asks();
        picture("new");
        CHECK(press(S3_KEY_ESC));
        build(&card, "tetris", "A game with a name that is long", "0.1.0-alpha.99", 0x3c);
        build(&flash[0], "tetris", "Tetris", "0.1.0-alpha.98", 0x11);
        CHECK(permit_add(flash[0].sha256, NULL));
        asks();
        picture("replaces");
        store_fails();
        CHECK(press(S3_KEY_ENTER));
        picture("unsaved");
        CHECK(press(GO_HOME));
        /* The same under the id of an official app. */
        fresh();
        titled = true;
        build(&card, "tetris", "A game with a name that is long", "0.1.0-alpha.99", 0x3c);
        build(&flash[0], "tetris", "Tetris", "0.1.0-alpha.98", 0x11);
        CHECK(permit_add(flash[0].sha256, NULL));
        asks();
        picture("version");
        store_fails();
        CHECK(press(S3_KEY_ENTER));
        picture("version-unsaved");
        CHECK(press(GO_HOME));
        reason("unlisted", TEXT_CARD_OUT_UNLISTED);
        reason("off", TEXT_CARD_OUT_OFF);
        reason("reserved", TEXT_CARD_OUT_RESERVED);

        fresh();
        CHECK(permit_switch(false) && s3_sideload_list(&d));
        picture("list-off");
        CHECK(press(S3_KEY_ENTER));
        picture("warning");
        CHECK(press(S3_KEY_RIGHT));
        picture("warning-on");
        CHECK(press(S3_KEY_ENTER) && press(GO_HOME));
        some();
        CHECK(s3_sideload_list(&d));
        picture("list");
        for (int k = 0; k < 6; ++k)
            CHECK(press(S3_KEY_DOWN));
        picture("list-end");
        CHECK(press(S3_KEY_ENTER));
        picture("gone");
        CHECK(press(S3_KEY_ESC) && press(S3_KEY_UP) && press(S3_KEY_UP) && press(S3_KEY_ENTER));
        picture("app");
        stuck = true;
        CHECK(press(S3_KEY_ENTER));
        picture("app-unsaved");
        CHECK(press(S3_KEY_ESC));
        while (list()->selected)
            CHECK(press(S3_KEY_UP));
        store_fails();
        CHECK(press(S3_KEY_ENTER));
        picture("list-unsaved");
        fresh();
        some();
        CHECK(s3_sideload_list(&d) && press(S3_KEY_DOWN) && press(S3_KEY_ENTER));
        picture("stop");
        CHECK(press(S3_KEY_RIGHT) && press(S3_KEY_ENTER));
        picture("list-quiet");
        fresh();
        CHECK(s3_adjust(PREF_LANGUAGE, 1));
    }
}

/* A name longer than the page has room for is cut at a character. */
static void names(void)
{
    fresh();
    asks();
    page_t c;
    char text[NAME + 3];
    memset(text, 'a', sizeof text);
    memcpy(text + NAME - 2, "\xc4\x85", 2); /* Its last byte would be the end. */
    text[NAME + 2] = 0;
    take_name(&c, text);
    CHECK_EQ(strlen(c.name), NAME - 2);
    text[NAME - 2] = 0;
    take_name(&c, text);
    CHECK(!strcmp(c.name, text));
}

int main(void)
{
    printf("The list takes %zu bytes of the page's %d\n", sizeof(list_t), (int)(OS_APP_PAGE - S3_APPS_STATE));
    answers();
    keys();
    versions();
    undone();
    troubles();
    quiet();
    names();
    listing();
    switching();
    asking();
    removing();
    pictures();
    TEST_END();
}
