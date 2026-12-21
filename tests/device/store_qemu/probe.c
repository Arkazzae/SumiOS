/* QEMU only. The native Store and system update over the service network,
 * end to end, with nothing leaving the machine.
 *
 * The network is svc_qemu's: a lease from slirp under restrict=on, the time
 * and names from the runner through the hub, HTTPS from the runner through
 * guestfwd with a CA made for each build. The update key is made for each
 * build too. This image and its loader trust it as SUMIOS_TEST_KEY, and no
 * other build does.
 *
 * On A, the factory slot, it installs Level from the runner's index into
 * the apps partition, then looks for an update and installs it
 * into B. The runner resets the emulated flash and checks what the loader
 * starts next. On B, on trial, it reports and confirms itself. */
#include <string.h>
#include "boot/uart.h"
#include "boot/loader/trial.h"
#include "card/apps.h"
#include "flash.h"
#include "clock.h"
#include "fiber.h"
#include "scheduler.h"
#include "ip/opencores.h"
#include "svc/app_store.h"
#include "svc/net.h"
#include "svc/svc.h"
#include "svc/system.h"
#include "svc/system_update.h"
#include "svc/tasks.h"
#include "update/ota.h"
#include "ca.h"
#include "pins.h"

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

enum { LEVEL, SNAKE, APPS };
static const char *const names[APPS] = {[LEVEL] = "level", [SNAKE] = "snake"};
static const image_t images[APPS] = {[LEVEL] = TEST_PIN};
static _Alignas(4) uint8_t page[8192];

/* Each app has a page of the apps partition here. */
static uint32_t place(unsigned i)
{
    return i * OS_APP_PAGE;
}

static const image_t *pin(unsigned i)
{
    return i < APPS && images[i].size ? &images[i] : NULL;
}

static bool present(unsigned i)
{
    uint32_t word;
    return i < APPS && s3_library_read(place(i), &word, 4) && word != UINT32_MAX;
}

static uint8_t *buffer(unsigned size)
{
    return size <= sizeof page ? page : NULL;
}

static bool stage(unsigned i, const uint8_t *bytes)
{
    if (!pin(i))
        return false;
    for (uint32_t at = 0; at < images[i].size; at += S3_PAGE) {
        uint32_t back[S3_PAGE / 4], n = images[i].size - at;
        n = n < S3_PAGE ? n : S3_PAGE;
        if ((!(at % S3_SECTOR) && !s3_library_erase(place(i) + at)) ||
            !s3_library_program(place(i) + at, bytes + at, n) ||
            !s3_library_read(place(i) + at, back, n) || memcmp(back, bytes + at, n))
            return false;
    }
    return true;
}

static const svc_store_board_t store_board = {
    .names = names, .count = APPS, .pin = pin, .present = present,
    .buffer = buffer, .stage = stage,
};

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

static bool store(void)
{
    link_store_t f = {0};
    uint32_t start = now();
    if (!svc_store_look(NULL) || !until(svc_store_busy, true, WAIT))
        return fail("!store-look\n");
    svc_store_facts(&f);
    line_t l = {0};
    put(&l, "@store-ready");
    number(&l, f.state);
    number(&l, f.total);
    number(&l, f.count);
    const svc_store_offer_t *o = svc_store_offer(LEVEL);
    number(&l, o ? o->state : -1);
    o = svc_store_offer(SNAKE);
    number(&l, o ? o->state : -1);
    number(&l, now() - start);
    peak(&l);
    say(&l);
    start = now();
    if (!svc_store_install(LEVEL, f.token) || !until(svc_store_busy, true, WAIT))
        return fail("!store-install\n");
    svc_store_facts(&f);
    l = (line_t){0};
    put(&l, "@store-done");
    number(&l, f.state);
    number(&l, f.why);
    number(&l, f.done);
    number(&l, present(LEVEL));
    number(&l, now() - start);
    peak(&l);
    say(&l);
    return f.state == LINK_STORE_DONE;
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
    svc_store_bind(&store_board);
    svc_update_bind(&update_board);
    if (network() && store() && update())
        emit("@probe-done\n");
}
