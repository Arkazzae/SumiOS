/* CPU0's limits on the Bluetooth controller (vendor/watch.c), with the real
 * adapter and rings and the controller written from the specification
 * (hci_model.c). CPU1, the library and the modem are stand-ins here that stop
 * wherever the test says and refuse a start that finds something of the last
 * one. The real library is stopped the same way in the lab's CPU model. */
#include "../vendor/watch.h"
#include "../vendor/bluetooth.h"
#include "../vendor/data.h"
#include "../vendor/kernel.h"
#include "../vendor/heap.h"
#include "../vendor/port_s3.h"
#include "../vendor/radio.h"
#include "hci_model.h"
#include "../../../tests/test.h"
#include <string.h>

enum { TAKES = 41, MHZ = 240 };         /* ms for a start */

static vh_t adapter;
static hci_model_t m;
static uint8_t memory[1000], to_data[VB_RING], from_data[VB_RING];
static ble_host_t *const HOST = (ble_host_t *)memory;
static uint32_t now = 0xfffffc00;       /* the clock runs over soon */
static unsigned events;

/* What the test breaks. */
static enum { NOWHERE, AT_START, RUNNING, AT_STOP } hangs;
static enum { STARTS, REFUSES, NO_MEMORY } starts;

/* ---- CPU1 and what it leaves behind */

static struct {
    bool in_reset, supplied, spoilt, closing;
    uint32_t since;
    unsigned looks;
} chip = {.in_reset = true};

vb_facts_t vb_facts;
vh_ring_t vb_to, vb_from;
vp_fault_t vp_fault;
static size_t given;

void vk_heap_init(void) { given = 0; }
bool vk_heap_add(void *base, size_t size)
{
    CHECK(base == memory);
    given = size;
    return true;
}
void *vk_malloc(size_t size) { (void)size; return NULL; }
void vk_free(void *p) { (void)p; }
void vk_init(uint32_t mhz, void *(*take)(size_t), void (*give)(void *))
{
    CHECK(mhz == MHZ && take == vk_malloc && give == vk_free);
}
vk_task_t *vk_task_start(void (*fn)(void *), const char *name, uint32_t size, void *arg, unsigned priority)
{
    CHECK(fn == vb_task && name && size == 4096 && !arg && priority < 23);
    return starts == NO_MEMORY ? NULL : (vk_task_t *)memory;
}
void vk_run(void) { CHECK_EQ(given, sizeof memory); }
void vb_task(void *unused) { (void)unused; }

void vb_open(void)
{
    CHECK(chip.in_reset);
    memset(to_data, 0, sizeof to_data);
    memset(from_data, 0, sizeof from_data);
    vh_ring_init(&vb_to, to_data, sizeof to_data);
    vh_ring_init(&vb_from, from_data, sizeof from_data);
    chip.closing = false;
    vb_facts = (vb_facts_t){.state = VB_STARTING};
}
void vb_kick(void) {}
void vb_close(void) { chip.closing = true; }

void vd_load(void)
{
    CHECK(chip.in_reset);
    chip.spoilt = false;
}

void vp_start(void (*main)(void))
{
    CHECK(chip.in_reset && !chip.supplied && !chip.spoilt);
    memset(&vp_fault, 0, sizeof vp_fault);
    chip.in_reset = false;
    chip.supplied = chip.spoilt = true;
    chip.since = now;
    model_init(&m, &vb_to, &vb_from);
    main();
}
void vp_stop(void) { chip.in_reset = true; }
void vr_cut(void)
{
    CHECK(chip.in_reset);
    memset(memory, 0x5a, sizeof memory);    /* the core writes there until now */
    chip.supplied = false;
}

/* One look of CPU1. */
static void other_cpu(void)
{
    if (chip.in_reset || vp_fault.kind)
        return;
    switch (vb_facts.state) {
    case VB_STARTING:
        vb_facts.step = VB_ENABLE;
        if (hangs == AT_START || now - chip.since < TAKES)
            return;
        if (starts == REFUSES) {
            vb_facts.error = -7;
            vb_facts.state = VB_FAILED;
            return;
        }
        vb_facts.step = VB_RUNS;
        vb_facts.state = VB_ON;
        break;
    case VB_ON:
        if (hangs == RUNNING)
            return;
        model_run(&m);
        if (chip.closing) {
            vb_facts.step = VB_DISABLE;
            vb_facts.state = VB_STOPPING;
        }
        break;
    case VB_STOPPING:
        if (hangs == AT_STOP)
            return;
        vb_facts.step = VB_DONE;
        vb_facts.state = VB_OFF;
        break;
    default:
        break;
    }
}

/* ---- CPU0 */

void ble_controller_event(ble_host_t *host, const ble_event_t *event)
{
    (void)event;
    CHECK(host == HOST);
    ++events;
}
void ble_controller_acl(ble_host_t *host, uint16_t handle, uint8_t boundary, const uint8_t *data, uint16_t size)
{
    (void)host, (void)handle, (void)boundary, (void)data, (void)size;
}

static void look(void)
{
    CHECK(!chip.in_reset && chip.supplied);     /* so CPU1 can still be asked */
    CHECK(vw_facts.state != VW_OFF);
    ++chip.looks;
}

static void start(void) { vw_start(&adapter, HOST, memory, sizeof memory, MHZ, now); }

/* Until the state is that. Returns the ms it took, or `most`. */
static uint32_t until(vw_state_t state, uint32_t most)
{
    uint32_t from = now;
    while (vw_facts.state != state && now - from < most) {
        ++now;
        other_cpu();
        uint32_t wait = vw_poll(now);
        CHECK(vw_facts.state == VW_OFF ? wait == UINT32_MAX : wait <= VW_LOOK_MS);
    }
    return now - from;
}

static bool wiped(void)
{
    unsigned any = 0;
    for (unsigned i = 0; i < sizeof memory; ++i)
        any |= memory[i];
    for (unsigned i = 0; i < VB_RING; ++i)
        any |= to_data[i] | from_data[i];
    for (unsigned i = 0; i < VH_QUEUE; ++i)
        any |= adapter.queue[i];
    for (unsigned i = 0; i < VH_PACKET; ++i)
        any |= adapter.packet[i];
    return !any;
}

static bool advertise(void)
{
    static const ble_advertising_t a = {.interval_min = 48, .interval_max = 64, .own_type = 1, .channel_map = 7};
    const ble_controller_t *c = &adapter.controller;
    return c->set_random_address(c->context, (const uint8_t *)"\1\2\3\4\5\xc0") &&
           c->set_advertising_parameters(c->context, &a) && c->set_advertising_enable(c->context, true);
}

#define ENDED(why, where, code, all)                                            \
    do {                                                                        \
        CHECK_EQ(vw_facts.state, VW_OFF);                                       \
        CHECK_EQ(vw_facts.reason, why);                                         \
        CHECK_EQ(vw_facts.step, where);                                         \
        CHECK_EQ(vw_facts.error, code);                                         \
        CHECK_EQ(vw_facts.cuts, all);                                           \
        CHECK(chip.in_reset && !chip.supplied);                                 \
        CHECK_EQ(adapter.facts.state, VH_OFF);                                  \
        CHECK(wiped());                                                         \
        CHECK_EQ(vw_poll(now + 100000), UINT32_MAX);                            \
    } while (0)

/* All of it works: start, advertise, stop. */
static void whole(void)
{
    uint32_t cuts = vw_facts.cuts;
    hangs = NOWHERE;
    starts = STARTS;
    unsigned looks = chip.looks;
    start();
    CHECK_EQ(vw_facts.state, VW_STARTING);
    CHECK(until(VW_ON, 1000) < TAKES + 10);
    CHECK(advertise());
    until(VW_OFF, 50);
    CHECK_EQ(vw_facts.state, VW_ON);
    CHECK(m.advertising && !m.wrongs);
    vw_stop(now);
    CHECK_EQ(vw_facts.state, VW_STOPPING);
    CHECK(until(VW_OFF, 100) < 5);
    ENDED(VW_FINE, VB_DONE, 0, cuts);
    CHECK_EQ(chip.looks, looks + 1);
}

/* ---- */

static void at_the_start(void)
{
    uint32_t cuts = vw_facts.cuts;
    hangs = AT_START;
    start();
    CHECK_EQ(until(VW_OFF, 5000), VW_LIMIT_MS + 1);
    ENDED(VW_LATE, VB_ENABLE, 0, cuts + 1);
    whole();

    starts = REFUSES;
    start();
    CHECK(until(VW_OFF, 5000) <= TAKES + 1);
    ENDED(VW_FAILED, VB_ENABLE, -7, cuts + 2);
    whole();

    starts = NO_MEMORY;
    start();
    CHECK_EQ(until(VW_OFF, 5000), 1);
    ENDED(VW_FAILED, VB_SUPPLY, VB_NO_HEAP, cuts + 3);
    whole();

    hangs = AT_START;                   /* and now a fault, long before the limit */
    start();
    until(VW_OFF, 20);
    CHECK_EQ(vw_facts.state, VW_STARTING);
    vp_fault.kind = VP_EXCEPTION;
    CHECK_EQ(until(VW_OFF, 5000), 1);
    ENDED(VW_FAULT, VB_ENABLE, 0, cuts + 4);
    whole();

    hangs = RUNNING;                    /* started, but it answers no command */
    start();
    uint32_t took = until(VW_OFF, 5000);
    CHECK(took >= TAKES + VH_ANSWER_MS && took < TAKES + VH_ANSWER_MS + 20);
    ENDED(VW_BROKEN, VB_RUNS, 0, cuts + 5);
    CHECK_EQ(adapter.facts.reason, VH_NO_ANSWER);       /* still there for a report */
    whole();

    starts = STARTS;                    /* the owner changes their mind */
    hangs = NOWHERE;
    start();
    until(VW_OFF, 10);
    vw_stop(now);
    CHECK_EQ(vw_facts.state, VW_STOPPING);
    CHECK(until(VW_OFF, 5000) < TAKES);
    ENDED(VW_FINE, VB_DONE, 0, cuts + 5);
    whole();
}

static void running(void)
{
    uint32_t cuts = vw_facts.cuts;
    static const uint8_t PEER[6] = {1, 2, 3, 4, 5, 0xc6}, RAND[8] = {9}, KEY[16] = {1, 2, 3, 4, 5, 6, 7, 8};

    start();                            /* a link, and the key on its way */
    until(VW_ON, 1000);
    CHECK(advertise());
    until(VW_OFF, 20);
    model_connect(&m, PEER, 200);
    until(VW_OFF, 5);
    events = 0;
    model_ask_key(&m, RAND, 7);
    until(VW_OFF, 5);
    CHECK_EQ(events, 1);
    hangs = RUNNING;
    CHECK(adapter.controller.ltk_reply(adapter.controller.context, MODEL_HANDLE, KEY));
    unsigned there = 0;
    for (unsigned i = 0; i + 16 <= VB_RING; ++i)
        there += !memcmp(to_data + i, KEY, 16);
    CHECK_EQ(there, 1);
    uint32_t took = until(VW_OFF, 5000);
    CHECK(took >= VH_ANSWER_MS && took < VH_ANSWER_MS + 20);
    ENDED(VW_BROKEN, VB_RUNS, 0, cuts + 1);
    CHECK_EQ(adapter.facts.reason, VH_NO_ANSWER);
    CHECK(!advertise());                /* the host may still call, for nothing */
    whole();

    hangs = NOWHERE;                    /* with nothing to do */
    start();
    until(VW_ON, 1000);
    hangs = RUNNING;
    took = until(VW_OFF, 20000);
    CHECK(took >= VH_QUIET_MS && took < VH_QUIET_MS + VH_ANSWER_MS + 50);
    ENDED(VW_BROKEN, VB_RUNS, 0, cuts + 2);
    whole();

    start();
    until(VW_ON, 1000);
    vp_fault.kind = VP_DOUBLE;
    CHECK_EQ(until(VW_OFF, 5000), 1);
    ENDED(VW_FAULT, VB_RUNS, 0, cuts + 3);
    whole();

    start();                            /* at once, for the sleep say */
    until(VW_ON, 1000);
    vw_cut();
    ENDED(VW_FINE, VB_RUNS, 0, cuts + 3);
    vw_cut();
    vw_stop(now);
    ENDED(VW_FINE, VB_RUNS, 0, cuts + 3);
    whole();

    start();                            /* with a key that has not even left the adapter */
    until(VW_ON, 1000);
    CHECK(advertise());
    until(VW_OFF, 20);
    model_connect(&m, PEER, 200);
    until(VW_OFF, 5);
    model_ask_key(&m, RAND, 7);
    until(VW_OFF, 5);
    CHECK(adapter.controller.ltk_reply(adapter.controller.context, MODEL_HANDLE, KEY));
    CHECK(!wiped());
    vw_cut();
    ENDED(VW_FINE, VB_RUNS, 0, cuts + 3);
    whole();
}

static void at_the_stop(void)
{
    uint32_t cuts = vw_facts.cuts;
    start();
    until(VW_ON, 1000);
    hangs = AT_STOP;
    vw_stop(now);
    CHECK_EQ(until(VW_OFF, 5000), VW_LIMIT_MS + 1);
    ENDED(VW_LATE, VB_DISABLE, 0, cuts + 1);
    whole();

    start();                            /* it hung before, and nobody knew */
    until(VW_ON, 1000);
    hangs = RUNNING;
    vw_stop(now);
    until(VW_OFF, VW_LIMIT_MS / 2);
    vw_stop(now);                       /* asking again gives no more time */
    CHECK_EQ(until(VW_OFF, 5000), VW_LIMIT_MS + 1 - VW_LIMIT_MS / 2);
    ENDED(VW_LATE, VB_RUNS, 0, cuts + 2);
    whole();
}

/* CPU0 was busy for longer than the limits, and CPU1 was not. */
static void away(void)
{
    uint32_t cuts = vw_facts.cuts;
    start();
    now += 3 * VW_LIMIT_MS;
    CHECK(until(VW_ON, 1000) < 10);
    vw_start(NULL, NULL, NULL, 0, 0, now);      /* a second start is none */
    until(VW_OFF, 20);
    CHECK_EQ(vw_facts.state, VW_ON);
    vw_stop(now);
    other_cpu();
    other_cpu();
    now += 3 * VW_LIMIT_MS;
    CHECK_EQ(vw_poll(now), UINT32_MAX);
    ENDED(VW_FINE, VB_DONE, 0, cuts);
}

int main(void)
{
    CHECK_EQ(vw_poll(now), UINT32_MAX);
    vw_last_look = look;
    whole();
    at_the_start();
    running();
    at_the_stop();
    away();
    vw_last_look = NULL;                /* nobody has to look */
    start();
    vw_cut();
    ENDED(VW_FINE, VB_SUPPLY, 0, vw_facts.cuts);
    TEST_END();
}
