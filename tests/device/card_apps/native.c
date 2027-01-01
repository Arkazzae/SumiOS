/* Apps on the card through the board's library, flash and gate, on an
 * emulated card (card.c) and flash prepared by fixture.py: four apps that
 * are only in flash, six pages free, and on the card wide (four pages),
 * narrow, spare (one page) and probe on a signed list, foreign off it, and
 * mismatch, whose bytes the list names under another id. Probe imports
 * services no other app uses; the board refuses them in absent.c. The first
 * start ends with the owner allowing foreign, and the second one opens it
 * from flash without the card. Only for emulator disks. */
#include "card/apps.h"
#include "card/files.h"
#include "card/permit.h"
#include "store.h"
#include "update/official.h"
#include "boot/mapper.h"
#include "boot/uart.h"
#include "boot/loader/trial.h"
#include "tests/card_model.h"
#include "clock.h"
#include "card.h"
#include "fixture.h"
#include "table.h"
#include "probe.h"
#include "sumios/play.h"
#include "sumios/vpn.h"
#include <string.h>

/* The table of services by the slots of exports.h, as the board's. Only
 * what probe imports is there; any other call stops the test. */
#define EXPORT(name) SLOT_##name,
enum {
#include "exports.h"
    TABLE
};
#undef EXPORT
enum { PAGE = (OS_APP_DATA & 0x1ffffff) / OS_APP_PAGE };
static struct {
    uint32_t count;
    void (*functions[TABLE])(void);
} services;

static void unexpected(void)
{
    emit("!apps-service\n");
    for (;;) {
    }
}

static void services_start(void)
{
    services.count = TABLE;
    for (unsigned i = 0; i < TABLE; ++i)
        services.functions[i] = unexpected;
    services.functions[SLOT_os_vpn_status] = (void (*)(void))os_vpn_status;
    services.functions[SLOT_os_vpn_mode] = (void (*)(void))os_vpn_mode;
    services.functions[SLOT_os_vpn_connect] = (void (*)(void))os_vpn_connect;
    services.functions[SLOT_os_vpn_start] = (void (*)(void))os_vpn_start;
    services.functions[SLOT_os_vpn_disconnect] = (void (*)(void))os_vpn_disconnect;
    services.functions[SLOT_os_vpn_forget] = (void (*)(void))os_vpn_forget;
    services.functions[SLOT_os_play_album] = (void (*)(void))os_play_album;
}

static unsigned writes; /* Also gives the image a BSS for start.S. */
static _Alignas(16) uint8_t state[S3_APPS_STATE], work[S3_APPS_WORK];
static uint8_t used[LIBRARY_PAGES_MAX];
static uint32_t lent;

static bool program(uint32_t at, const void *bytes, unsigned n)
{
    ++writes;
    return s3_library_program(at, bytes, n);
}

static bool erase(uint32_t at)
{
    ++writes;
    return s3_library_erase(at);
}

static const uint8_t *window(uint32_t offset, unsigned pages)
{
    s3_library_window(PAGE, offset, pages);
    return (const uint8_t *)OS_APP_DATA;
}

/* The card's timeouts follow the ROM's clock. Files keep no times here. */
unsigned s3_ticks_us;

bool os_time(os_time_t *out)
{
    (void)out;
    return false;
}

static const os_app_t *map(const image_t *pin, uint32_t address)
{
    const os_app_t *app = s3_map_package(pin, address, TABLE, window);
    if (app)
        *(const void *volatile *)OS_TABLE_AT = &services;
    return app;
}

static void offer(void *bytes, size_t size)
{
    s3_official_card(bytes, size);
}

static bool load(uint8_t *out)
{
    memcpy(out, used, sizeof used);
    return true;
}

static void save(const uint8_t *in)
{
    memcpy(used, in, sizeof used);
}

static void *memory(void)
{
    return state;
}

static uint32_t lent_count(void)
{
    return lent;
}

/* Each start of data takes the next place. */
static uint32_t turn(void)
{
    static uint32_t n;
    return n++;
}

static const s3_apps_board_t board = {
    .flash = {(const uint8_t *)S3_LIBRARY_VIEW, S3_LIBRARY_PAGES, s3_library_read, program, erase},
    .map = map, .listed = s3_official, .named = s3_official_named, .each = s3_official_each, .offer = offer,
    .load = load, .save = save, .working = s3_watchdog_progress, .memory = memory,
    .lent = lent_count, .random = turn, .says = permit_says, .allowed = permit_has,
};

static bool installed(const char *id)
{
    int k = s3_apps_find(id);
    return k >= 0 && s3_apps_app(k, "en").flash;
}

/* Opens the app and checks the sum it read over all its constants. */
static s3_apps_open_t opened(const char *id, uint32_t words)
{
    const os_app_t *app = NULL;
    const os_package_t *package = NULL;
    int k = s3_apps_find(id);
    if (k < 0)
        return S3_APPS_GONE;
    s3_apps_open_t why = s3_apps_open(k, work, &app, &package);
    if (why != S3_APPS_READY)
        return app || package ? S3_APPS_GONE : why;
    if (strcmp(package->id, id))
        return S3_APPS_GONE;
    fixture_t f = {0};
    app->open(&f, 0);
    bool ok = f.sum == fixture_sum(words) && f.last == WORD(words - 1) &&
              app->draw(&f, NULL, 0) == f.sum;
    app->close(&f);
    return ok ? S3_APPS_READY : S3_APPS_GONE;
}

/* Opens probe, which calls each service it imports in open(). */
static bool probed(void)
{
    const os_app_t *app = NULL;
    const os_package_t *package;
    int k = s3_apps_find("probe");
    if (k < 0 || s3_apps_open(k, work, &app, &package) != S3_APPS_READY)
        return false;
    probe_t p = {0};
    app->open(&p, 0);
    app->close(&p);
    return p.opened == PROBE_OPENED && p.state == OS_VPN_UNAVAILABLE &&
           p.mode == OS_VPN_TAILSCALE && !p.accepted;
}

static unsigned fillers(void)
{
    unsigned n = 0;
    for (char c = 'a'; c < 'a' + FILLERS; ++c)
        n += installed((char[]){'f', 'i', 'l', 'l', 'e', 'r', '-', c, 0});
    return n;
}

/* Data of an open app in the four pages that are free before wide comes, over
 * a page's end. Each time it is read through the view that is mapped all along,
 * so a line of the cache that stayed behind would show. */
static uint32_t word(uint32_t i, uint32_t round)
{
    return (i + round) * 2654435761u;
}

static const uint32_t *piece(uint32_t round)
{
    enum { STEP = CATALOG_SECTOR, SIZE = 18 * STEP + 100 };
    _Static_assert(STEP <= sizeof work, "a step in the library's work");
    uint32_t *step = (uint32_t *)(void *)work;
    const uint32_t *begin = NULL;
    if (!s3_apps_data_start(SIZE))
        return NULL;
    for (uint32_t at = 0; at < SIZE; at += STEP) {
        uint32_t n = SIZE - at < STEP ? SIZE - at : STEP;
        for (uint32_t i = 0; i < n / 4; ++i)
            step[i] = word(at / 4 + i, round);
        const uint32_t *now = s3_apps_data_add(step, n);
        if (!now || (at && now != begin) || now[at / 4] != word(at / 4, round))
            return NULL;
        begin = now;
    }
    for (uint32_t i = 0; i < SIZE / 4 + 4; ++i)
        if (begin[i] != (i < SIZE / 4 ? word(i, round) : 0))
            return NULL;
    return begin;
}

static bool data(void)
{
    enum { ALL = 4 * OS_APP_PAGE - 16 };
    uint32_t longest;
    s3_apps_add_t other;
    if (s3_apps_data_room(&longest) != ALL || longest != ALL)
        return false;
    const uint32_t *first = piece(1), *second = piece(2);
    if (!first || !second || first == second || first[0] != word(0, 1) ||
        s3_apps_add_begin(&other, "wide", WIDE_SIZE) != S3_APPS_FULL)
        return false;
    s3_apps_data_end();
    /* The same again costs nothing, and other data takes the place of it. */
    unsigned before = writes;
    if (piece(1) != first || writes != before)
        return false;
    s3_apps_data_end();
    for (uint32_t round = 3; round < 9; ++round) {
        if (!piece(round))
            return false;
        if (round % 2 == 0) /* Two fit from wherever the first one starts. */
            s3_apps_data_end();
    }
    return s3_apps_data_room(&longest) == ALL && longest == ALL && fillers() == FILLERS;
}

static const uint8_t foreign[32] = FOREIGN_SHA;

/* The owner's two answers, the switch and this build. The partition is full,
 * so foreign takes the page of the app opened longest ago. */
static bool outside(void)
{
    model.disconnected = false;
    unsigned before = writes;
    const s3_apps_question_t *q = (const s3_apps_question_t *)(const void *)work;
    if (!permit_switch(true) || opened("foreign", NARROW_WORDS) != S3_APPS_ASKS || writes != before ||
        installed("foreign") || strcmp(q->id, "foreign") ||
        q->size != NARROW_SIZE || q->replaces || q->titled || memcmp(q->sha256, foreign, sizeof foreign)) {
        emit("!outside-asks\n");
        return false;
    }
    emit("@outside-asks\n");
    if (!permit_add(foreign, NULL) || opened("foreign", NARROW_WORDS) != S3_APPS_READY ||
        !installed("foreign") || fillers() != FILLERS || !s3_store_flush()) {
        emit("!outside-allowed\n");
        return false;
    }
    s3_files_release();
    emit("@outside-allowed\n");
    return true;
}

/* The next start, with the list from flash and no card. Nothing is written to
 * the apps, and foreign stays there whatever the owner says. */
static bool outside_again(void)
{
    model.disconnected = true;
    unsigned before = writes;
    if (!permit_on() || !permit_has(foreign) || opened("foreign", NARROW_WORDS) != S3_APPS_READY) {
        emit("!outside-again\n");
        return false;
    }
    emit("@outside-again\n");
    if (!permit_switch(false) || opened("foreign", NARROW_WORDS) != S3_APPS_OFF ||
        !permit_switch(true) || opened("foreign", NARROW_WORDS) != S3_APPS_READY) {
        emit("!outside-off\n");
        return false;
    }
    emit("@outside-off\n");
    if (!permit_drop(foreign) || opened("foreign", NARROW_WORDS) != S3_APPS_ASKS ||
        !installed("foreign") || writes != before) {
        emit("!outside-dropped\n");
        return false;
    }
    emit("@outside-dropped\n");
    return true;
}

void probe(void)
{
    emit("@apps-start\n");
    services_start();
    s3_ticks_us = s3_clock_mhz(*(volatile uint32_t *)0x600c0060, *(volatile uint32_t *)0x600c0010);
    card_map();
    map_flash_pages(S3_LIBRARY_ENTRY, S3_APPS, S3_LIBRARY_PAGES);
    if (!s3_store_mount(work, S3_STORE_SCRATCH)) {
        emit("!apps-store\n");
        return;
    }
    s3_apps_start(&board, TABLE);
    if (permit_has(NULL)) {
        if (outside_again()) {
            s3_confirm_boot();
            emit("@apps-done\n");
        }
        return;
    }
    if (s3_apps_count() != FILLERS || fillers() != FILLERS || s3_official_named("wide", 0)) {
        emit("!apps-flash\n");
        return;
    }
    /* The card's list is stored, then /apps is read onto the shelf. */
    if (!s3_apps_look(work, true) || s3_apps_count() != FILLERS + 6 ||
        !s3_official_named("wide", WIDE_SIZE) || installed("wide") || installed("foreign")) {
        emit("!apps-look\n");
        return;
    }
    emit("@apps-look\n");
    unsigned before = writes;
    if (opened("foreign", NARROW_WORDS) != S3_APPS_OFF || writes != before ||
        installed("foreign")) {
        emit("!apps-foreign\n");
        return;
    }
    emit("@apps-foreign\n");
    /* Its id is on the list, so it is copied. Its bytes are listed under
     * another id, so it does not run and the copy goes. */
    if (opened("mismatch", NARROW_WORDS) != S3_APPS_UNLISTED || writes == before ||
        installed("mismatch")) {
        emit("!apps-mismatch\n");
        return;
    }
    emit("@apps-mismatch\n");
    /* The page it had is free again, and spare is the first app copied. */
    if (opened("spare", NARROW_WORDS) != S3_APPS_READY || !installed("spare")) {
        emit("!apps-spare\n");
        return;
    }
    emit("@apps-spare\n");
    /* No other app here has its imports. */
    if (!probed() || !installed("probe")) {
        emit("!apps-probe\n");
        return;
    }
    emit("@apps-probe\n");
    if (!data()) {
        emit("!apps-data\n");
        return;
    }
    emit("@apps-data\n");
    /* Four pages fit in the four still free. */
    if (opened("wide", WIDE_WORDS) != S3_APPS_READY || !installed("wide") ||
        fillers() != FILLERS) {
        emit("!apps-wide\n");
        return;
    }
    emit("@apps-wide\n");
    /* The partition is full: narrow takes the place of spare, opened
     * longest ago, whose file is on the card. Apps only in flash stay. */
    if (opened("narrow", NARROW_WORDS) != S3_APPS_READY || !installed("narrow") ||
        !installed("wide") || fillers() != FILLERS || installed("spare")) {
        emit("!apps-evict\n");
        return;
    }
    emit("@apps-evict\n");
    /* Without the card, from the memory made again: the three run from
     * flash with no writes, and foreign still refuses. */
    model.disconnected = true;
    ++lent;
    memset(state, 0xa5, sizeof state);
    before = writes;
    if (opened("wide", WIDE_WORDS) != S3_APPS_READY ||
        opened("narrow", NARROW_WORDS) != S3_APPS_READY || !probed() ||
        opened("foreign", NARROW_WORDS) != S3_APPS_OFF || writes != before) {
        emit("!apps-without-card\n");
        return;
    }
    s3_files_release();
    emit("@apps-without-card\n");
    if (!outside())
        return;
    s3_confirm_boot();
    emit("@apps-done\n");
}
