/* CPU0's limits on the Bluetooth controller (vendor/watch.c), with the real
 * adapter and rings and the controller written from the specification
 * (hci_model.c). CPU1, the library and the modem are stand-ins,
 * vendor_ble_chip.h. The real library is stopped the same way in the lab's CPU
 * model. */
#include "vendor_ble_chip.h"

static vh_t adapter;
static uint8_t memory[2 * VB_RING + 1000];
static ble_host_t *const HOST = (ble_host_t *)memory;
static unsigned events;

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

static void start(void) { vw_start(&adapter, HOST, memory, sizeof memory, 240, now); }

/* Until the state is that. Returns the ms it took, or `most`. */
static uint32_t until(vw_state_t state, uint32_t most)
{
    uint32_t from = now;
    while (vw_facts.state != state && now - from < most) {
        ++now;
        other_cpu();
        uint32_t wait = vw_poll(now);
        CHECK(vw_facts.state == VW_OFF ? wait == UINT32_MAX : wait <= VW_LOOK_MS);
        CHECK(!vw_waits() || !wait);
    }
    return now - from;
}

static bool wiped(void)
{
    unsigned any = 0;
    for (unsigned i = 0; i < sizeof memory; ++i)
        any |= memory[i];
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
        CHECK(chip.in_reset && !chip.supplied && !chip.spoilt);                 \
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
    CHECK(chip.lent == memory && chip.heap == sizeof memory - 2 * VB_RING);
    CHECK(until(VW_ON, 1000) < TAKES + 20);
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
        there += !memcmp(memory + i, KEY, 16);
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
    CHECK(until(VW_ON, 1000) < 20);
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
