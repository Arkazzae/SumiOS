/* QEMU only. The native Store and system update over the service network,
 * end to end, with nothing leaving the machine.
 *
 * The network is svc_qemu's: a lease from slirp under restrict=on, the time
 * and names from the runner through the hub, HTTPS from the runner through
 * guestfwd with a CA made for each build. The update key is made for each
 * build too. This image and its loader trust it as SUMIOS_TEST_KEY, and no
 * other build does.
 *
 * On A, the factory slot, it takes the runner's signed list, installs Clock
 * from the index into the apps partition, removes it and installs it again.
 * No card is in. Then it looks for an update and installs it
 * into B. The runner resets the emulated flash and checks what the loader
 * starts next. On B, on trial, it reports and confirms itself. */
#include <string.h>
#include "boot/uart.h"
#include "boot/loader/trial.h"
#include "card/apps.h"
#include "tests/card_model.h"
#include "boot/mapper.h"
#include "flash.h"
#include "clock.h"
#include "fiber.h"
#include "scheduler.h"
#include "ip/opencores.h"
#include "svc/app_store.h"
#include "svc/settings.h"
#include "svc/net.h"
#include "svc/svc.h"
#include "svc/system.h"
#include "svc/system_update.h"
#include "svc/tasks.h"
#include "update/official.h"
#include "update/ota.h"
#include "ca.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define ROUTER (10u << 24 | 2u << 8 | 2u)
#define RESOLVER (10u << 24 | 2u << 8 | 53u)
enum { WAIT = 120000 };

static struct {
    oeth_t eth;
    s3_task_t task;
    s3_clock_t clock;
    unsigned per_ms;
    int64_t wall;
    bool known;
} g;

static uint32_t cycles(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

static uint32_t now(void)
{
    return s3_clock_update(&g.clock, cycles(), g.per_ms);
}

static void set_time(void *context, int64_t utc_us)
{
    (void)context;
    g.wall = utc_us - (int64_t)now() * 1000;
    g.known = true;
}

int64_t svc_utc(void)
{
    return g.known ? (g.wall + (int64_t)now() * 1000) / 1000000 : 0;
}

void svc_random(void *out, size_t size)
{
    ip_random(svc_net_stack(), out, size);
}

/* One piece of a handshake a turn. */
uint32_t svc_count(void)
{
    return 0;
}

uint32_t svc_turn(void)
{
    return 0;
}

/* ---- Output ------------------------------------------------------------ */

typedef struct {
    char text[256];
    unsigned size;
} line_t;

static void put(line_t *l, const char *s)
{
    while (*s && l->size < sizeof l->text - 2)
        l->text[l->size++] = *s++;
}

static void number(line_t *l, int64_t v)
{
    char d[24];
    unsigned k = 0;
    uint64_t u = v < 0 ? (uint64_t)-v : (uint64_t)v;
    do {
        d[k++] = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    if (v < 0)
        d[k++] = '-';
    put(l, " ");
    while (k) {
        char c[2] = {d[--k], 0};
        put(l, c);
    }
}

static void say(line_t *l)
{
    l->text[l->size++] = '\n';
    l->text[l->size] = 0;
    emit(l->text);
}

static bool fail(const char *why)
{
    emit(why);
    return false;
}

/* ---- The board's part of the Store ---------------------------------------- */

static _Alignas(16) uint8_t state_of_library[S3_APPS_STATE], room[SVC_STORE_ROOM];

/* As app_host.c: never the board's own memory on a fiber. */
static void *memory(void)
{
    return s3_fiber_self() ? NULL : state_of_library;
}

static const s3_apps_board_t library = {
    .flash = {(const uint8_t *)S3_LIBRARY_VIEW, S3_LIBRARY_PAGES, s3_library_read, s3_library_program,
              s3_library_erase},
    .listed = s3_official, .named = s3_official_named, .each = s3_official_each, .memory = memory,
};

/* Set at the start. The card's timeouts divide by it. */
unsigned s3_ticks_us;
bool model_sector(uint32_t lba, uint8_t out[512]) { (void)lba, (void)out; return false; }

int network_ready(void);
int network_ready(void) { return svc_net_online() ? 0 : OS_OFFLINE; }
bool os_time(os_time_t *t) { (void)t; return false; }
const char *os_language(void) { return "en"; }
bool settings_forget(const char *id, const os_package_t *p) { (void)id, (void)p; return true; }
void settings_gone(const char *id) { (void)id; }
void s3_notify_gone(const char *id) { (void)id; }
bool settings_files(const char *id, const os_package_t *p) { (void)id, (void)p; return false; }

static const svc_update_board_t update_board = {
    .io = &s3_slot_io, .running = OTA_RUNNING, .built = STORE_QEMU_BUILT,
};

/* ---- The runtime's loop ------------------------------------------------ */

static void turn(void)
{
    uint32_t t = now();
    svc_net_arm(&g.task, t);
    uint32_t wait = s3_wait(&g.task, 1, t);
    if (!wait) {
        s3_run(&g.task, 1, NULL, t);
        return;
    }
    if (wait > 50)
        wait = 50;
    s3_idle_until(g.clock.boundary + wait * g.per_ms);
}

static bool until(bool (*busy)(void), bool want_busy, uint32_t limit)
{
    for (uint32_t start = now(); busy() == want_busy;) {
        turn();
        if (now() - start > limit)
            return false;
    }
    return true;
}

static void peak(line_t *l)
{
    const s3_fiber_t *f = svc_task(0);
    number(l, (int64_t)s3_fiber_peak(f));
    number(l, (int64_t)f->size);
}

static bool network(void)
{
    if (!oeth_open(&g.eth))
        return fail("!open-eth\n");
    g.eth.link.up = true;
    svc_net_test_route(ROUTER, RESOLVER);
    if (!svc_net_attach(&g.eth.link, now()) || !until(svc_net_online, false, WAIT))
        return fail("!svc-lease\n");
    if (!until(svc_net_clock_set, false, WAIT) || !g.known)
        return fail("!svc-time\n");
    emit("@svc-online\n");
    return true;
}

/* The app's place on the page. */
static int offer(const link_store_t *f, const char *id)
{
    for (unsigned i = 0; f->apps && i < f->count; ++i)
        if (!strcmp(f->apps[i].id, id))
            return (int)i;
    return -1;
}

static bool installed(void)
{
    unsigned page = 0;
    const os_package_t *p = s3_apps_next(&page);
    return p && !strcmp(p->id, "clock") && s3_apps_genuine(p) && s3_apps_find("clock") >= 0;
}

/* Keep the probe protocol independent of the order of the Store states. */
static void store_state(line_t *l, const link_store_t *f)
{
    if (f->state == LINK_STORE_READY)
        put(l, " ready");
    else if (f->state == LINK_STORE_DONE)
        put(l, " done");
    else
        number(l, f->state);
}

static bool install(link_store_t *f)
{
    uint32_t start = now();
    int i = offer(f, "clock");
    if (i < 0)
        return fail("!store-offer\n");
    svc_store_install((unsigned)i, f->token);
    if (!until(svc_store_busy, true, WAIT))
        return fail("!store-install\n");
    svc_store_facts(f);
    line_t l = {0};
    put(&l, "@store-done");
    store_state(&l, f);
    number(&l, f->why);
    number(&l, f->done);
    number(&l, installed());
    number(&l, now() - start);
    peak(&l);
    say(&l);
    return f->state == LINK_STORE_DONE;
}

static bool store(void)
{
    link_store_t f = {0};
    uint32_t start = now();
    svc_store_look(room, "en", 0, true);
    if (!until(svc_store_busy, true, WAIT))
        return fail("!store-look\n");
    svc_store_facts(&f);
    line_t l = {0};
    int clock = offer(&f, "clock"), later = offer(&f, "later");
    put(&l, "@store-ready");
    store_state(&l, &f);
    number(&l, f.total);
    number(&l, f.count);
    number(&l, clock < 0 ? -1 : f.apps[clock].state);
    number(&l, later < 0 ? -1 : f.apps[later].state);
    number(&l, now() - start);
    peak(&l);
    say(&l);
    if (!install(&f))
        return false;
    clock = offer(&f, "clock");
    if (clock < 0)
        return fail("!store-offer\n");
    svc_store_remove((unsigned)clock, f.token);
    if (!until(svc_store_busy, true, WAIT))
        return fail("!store-remove\n");
    svc_store_facts(&f);
    l = (line_t){0};
    put(&l, "@store-removed");
    store_state(&l, &f);
    number(&l, installed());
    say(&l);
    if (!install(&f))
        return false;
    return svc_store_close() || fail("!store-close\n");
}

static bool update(void)
{
    link_update_t f = {0};
    uint32_t start = now();
    if (!svc_update_look() || !until(svc_update_busy, true, WAIT))
        return fail("!update-look\n");
    svc_update_facts(&f);
    line_t l = {0};
    put(&l, "@update-found ");
    number(&l, f.state);
    put(&l, " ");
    put(&l, f.version);
    number(&l, now() - start);
    peak(&l);
    say(&l);
    if (f.state != LINK_UPDATE_FOUND)
        return false;
    start = now();
    if (!svc_update_install() || !until(svc_update_busy, true, WAIT))
        return fail("!update-install\n");
    svc_update_facts(&f);
    l = (line_t){0};
    put(&l, "@update-done");
    number(&l, f.state);
    number(&l, f.why);
    number(&l, f.percent);
    number(&l, now() - start);
    peak(&l);
    say(&l);
    if (f.state != LINK_UPDATE_RESTARTING)
        return true;
    /* The native signature check runs without a park: its cost here. */
    ota_header_t h;
    if (!s3_slot_io.read(OTA_META_B, &h, sizeof h))
        return fail("!meta\n");
    uint32_t begin = cycles();
    bool ok = ota_authorize(&h, OTA_RUNNING);
    uint32_t spent = cycles() - begin;
    l = (line_t){0};
    put(&l, "@p256");
    number(&l, ok);
    number(&l, spent / g.per_ms);
    say(&l);
    return ok;
}

static const char *state(uint32_t s)
{
    return s == OTA_FACTORY ? "factory" : s == OTA_TRIAL ? "trial" : s == OTA_STABLE ? "stable" : "?";
}

void probe(void)
{
    s3_confirm_boot();
    unsigned mhz = s3_clock_mhz(REG(0x600c0060), REG(0x600c0010));
    if (!mhz)
        return (void)fail("!clock\n");
    g.per_ms = mhz * 1000;
    s3_ticks_us = mhz;
    g.clock.boundary = cycles();
    ota_running_t *r = OTA_RUNNING;
    line_t l = {0};
    put(&l, "@ota-running ");
    put(&l, r->slot == OTA_A ? "a " : r->slot == OTA_B ? "b " : "? ");
    put(&l, state(r->state));
    put(&l, " ");
    char v[33] = {0};
    memcpy(v, r->version, 32);
    put(&l, v);
    say(&l);
    if (r->state == OTA_TRIAL) {
        /* A runner that stops here leaves the trial unconfirmed. */
        for (uint32_t start = now(); now() - start < 1500;)
            s3_idle_until(g.clock.boundary + g.per_ms);
        emit(ota_confirm(&s3_slot_io, r) ? "@ota-confirmed\n" : "!ota-confirm\n");
        return;
    }
    if (r->slot != OTA_A)
        return;
    g.task.run = svc_net_run;
    static const uint8_t seed[32] = "SumiOS QEMU store test seed";
    svc_net_start(seed, set_time, now());
    svc_trust_test_ca(test_ca, sizeof test_ca);
    model.disconnected = true;
    map_flash_pages(S3_LIBRARY_ENTRY, S3_APPS, S3_LIBRARY_PAGES);
    s3_apps_start(&library, 1000);
    svc_update_bind(&update_board);
    if (network() && store() && update())
        emit("@probe-done\n");
}
