/* The register driver for advertising and connections, ble/peripheral.c,
 * under the real link layer and on a model of the core's
 * registers, ble_registers.c. test_ble_air.py runs a central written from
 * the specification on the same model. Here are the driver's own rules:
 * what it refuses, what happens at the worst moment, and every way in
 * which the core may differ from what the notes assume. */
#include "test.h"
#include "ble_registers.h"
#include <stddef.h>
#include <string.h>

enum { OFF, IDLE, WAITING, MISSED, RUNNING }; /* the driver's states */
enum { NOTHING, ADVERTISES, CONNECTED, CLOSED }; /* the link layer's */

static ble_ll_t ll;
static core_t core;
static ble_radio_t radio;
static ble_controller_t controller;
static ble_system_t sys;
static uint32_t seed;

static uint32_t next(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

/* Instead of a host. */
void ble_controller_event(ble_host_t *host, const ble_event_t *event)
{
    (void)host, (void)event;
}

void ble_controller_acl(ble_host_t *host, uint16_t handle, uint8_t boundary, const uint8_t *data, uint16_t size)
{
    (void)host, (void)handle, (void)boundary, (void)data, (void)size;
}

static bool random_bytes(void *c, uint8_t *out, unsigned size)
{
    (void)c;
    while (size--)
        *out++ = (uint8_t)next();
    return true;
}

static uint32_t milliseconds(void *c)
{
    (void)c;
    return core.clock / 1000;
}

static void begin(void)
{
    seed = 1;
    core_init(&core, &ll, &radio, 100, 0);
    sys = (ble_system_t){.milliseconds = milliseconds, .random = random_bytes};
    ble_ll_init(&ll, &radio, &sys, NULL, &controller);
}

/* The model's own complaints. */
static void clean(void)
{
    CHECK_EQ(hw.loud, 0);
    CHECK_EQ(hw.foreign, 0);
    CHECK_EQ(hw.unmapped, 0);
    CHECK_EQ(hw.left, 0);
    CHECK_EQ(hw.held, 0);
}

static void wait_us(uint32_t us)
{
    registers_run(hw.now + 2ull * us);
}

/* A central, as small as it can be. */
static struct {
    uint8_t sn, nesn;
    unsigned asked, answered; /* unknown control PDUs and their answers */
    unsigned wanted;
    uint8_t flight[4];        /* sent and not acknowledged: goes out again */
    bool terminate, closed;
    unsigned loss, damage;    /* percent */
} central;

static const uint8_t PEER[6] = {1, 2, 3, 4, 5, 0xC6};

static bool advertise(void)
{
    static const uint8_t NAME[] = {2, 1, 6};
    void *c = controller.context;
    const ble_advertising_t a = {.interval_min = 48, .interval_max = 80, .own_type = 1, .channel_map = 7};
    return controller.set_advertising_parameters(c, &a) && controller.set_advertising_data(c, NAME, 3) &&
           controller.set_scan_response(c, NAME, 3) && controller.set_advertising_enable(c, true);
}

static bool addressed(void)
{
    static const uint8_t OWN[6] = {9, 8, 7, 6, 5, 0xC4};
    return controller.set_random_address(controller.context, OWN);
}

/* Up to the start of the programmed event. False: it is not there. */
static bool begun(core_packet_t *out)
{
    if (!driver.event || hw.now > hw.opening + 4000000)
        return false;
    int32_t ahead = (int32_t)(driver.event->start - core.clock);
    if (ahead > 0)
        registers_run(hw.now - (hw.now & 1) + 2ull * (uint32_t)ahead);
    if (driver.state != RUNNING || !hw.active || !core_begin(&core, out))
        return false;
    CHECK_EQ(hw.channel, driver.event->channel);
    return true;
}

static void request(core_packet_t *in, unsigned kind, uint32_t time)
{
    uint8_t pdu[36] = {(uint8_t)(0xC0 | kind), kind == 5 ? 34 : 12};
    memcpy(pdu + 2, PEER, 6);
    memcpy(pdu + 8, ll.address, 6);
    /* Access 50655DAB, CRC init, window 2, offset 3, interval 24, latency 0,
     * timeout 100 (1 s), all channels, hop 9, 20 ppm. */
    static const uint8_t LINK[22] = {0xAB, 0x5D, 0x65, 0x50, 1, 2, 3, 2, 3, 0, 24, 0, 0, 0, 100, 0,
                                     0xFF, 0xFF, 0xFF, 0xFF, 0x1F, 0xE9};
    memcpy(pdu + 14, LINK, 22);
    core_frame(in, 0x8E89BED6, 0x555555, hw.channel, pdu, 2u + pdu[1]);
    in->time = time;
}

static bool join(void)
{
    core_packet_t in, out;
    for (unsigned i = 0; i < 10; i++) {
        if (!begun(&out)) {
            wait_us(1000);
            continue;
        }
        request(&in, 5, core.earliest);
        core_receive(&core, &in, &out);
        core_end(&core);
        if (ll.state == CONNECTED) {
            /* 1.25 ms and the offset after the end of the CONNECT_IND. */
            uint32_t want = in.time + 8 * (in.size + 1) + 1250 + 3 * 1250;
            CHECK((ll.anchor - want + 1) % 30000 <= 2); /* or an event later */
            unsigned loss = central.loss, damage = central.damage;
            memset(&central, 0, sizeof central);
            central.loss = loss;
            central.damage = damage;
            return true;
        }
    }
    return false;
}

/* One connection event with all its packets. */
static void exchange(void)
{
    core_packet_t in, out;
    if (!driver.event || driver.event->kind != BLE_RADIO_CONNECTION)
        return;
    const ble_radio_event_t *e = driver.event;
    uint32_t start = e->start, t = start + e->window / 2;
    int32_t ahead = (int32_t)(start - core.clock);
    if (ahead > 0)
        registers_run(hw.now - (hw.now & 1) + 2ull * (uint32_t)ahead);
    if (driver.state != RUNNING || !hw.active) {
        core_end(&core); /* it did not begin: until the driver gives it up */
        wait_us(200);
        return;
    }
    CHECK_EQ(hw.channel, e->channel);
    uint32_t first = t, last = ll.synced_at;
    bool heard = false;
    for (unsigned i = 0; i < 30 && !central.closed; i++) {
        uint8_t *pdu = central.flight;
        if (!pdu[0]) {
            bool ask = central.asked < central.wanted;
            memset(pdu, 0, 4);
            pdu[0] = ask || central.terminate ? 3 : 1;
            pdu[1] = ask ? 1 : central.terminate ? 2 : 0;
            pdu[2] = ask ? (uint8_t)(0x80 + central.asked % 64) : 2;
            pdu[3] = 0x13;
        }
        pdu[0] &= 3;
        bool more = central.asked + 1 < central.wanted;
        pdu[0] |= (uint8_t)(central.nesn << 2 | central.sn << 3 | more << 4);
        core_frame(&in, 0x50655DAB, 0x030201, hw.channel, pdu, 2u + pdu[1]);
        in.time = t;
        if (next() % 100 < central.damage) /* the CRC finds it */
            in.bytes[4 + next() % (in.size - 4u)] ^= (uint8_t)(1u << next() % 8);
        if (next() % 100 < central.loss || !core_receive(&core, &in, &out) || next() % 100 < central.loss)
            break;
        CHECK_EQ(out.time, in.time + 8 * (in.size + 1) + 150);
        heard |= !i;
        uint8_t back[CORE_PACKET];
        unsigned size = out.size - 4u;
        memcpy(back, out.bytes + 4, size);
        core_whiten(out.channel, back, size);
        if ((back[0] >> 2 & 1) != central.sn) {
            central.sn ^= 1;
            central.asked += pdu[1] == 1;
            central.closed |= pdu[1] == 2;
            more |= pdu[0] >> 4 & 1;
            pdu[0] = 0;
        }
        if ((back[0] >> 3 & 1) == central.nesn) {
            central.nesn ^= 1;
            if ((back[0] & 3) == 3 && back[2] == 7) {
                CHECK_EQ(back[3], 0x80 + central.answered % 64);
                central.answered++;
            }
        }
        t = out.time + 8 * (out.size + 1) + 150;
        if (!(back[0] & 16) && !more)
            break;
    }
    core_end(&core);
    if (heard && ll.synced_at != last) /* else the driver could not tell */
        CHECK(ll.synced_at - first + 1 <= 2);
}

static void poll(void)
{
    ble_ll_poll(&ll);
}

static bool link_up(void)
{
    begin();
    central.loss = 0;
    return addressed() && advertise() && join();
}

/* A whole life: advertise, connect, talk, part, and again. */
static void life(const char *what, unsigned loss)
{
    int failures = test_failures;
    for (unsigned round = 0; round < 2; round++) {
        CHECK(advertise());
        central.loss = 0;
        CHECK(join());
        central.loss = loss;
        for (unsigned i = 0; i < 40; i++) {
            central.wanted += i % 4 == 0 ? 3 : 0;
            exchange();
            poll();
        }
        for (unsigned i = 0; i < 60 && central.answered < central.wanted; i++) {
            exchange();
            poll();
        }
        CHECK_EQ(central.answered, 30);
        CHECK_EQ(central.asked, 30);
        CHECK_EQ(ll.state, CONNECTED);
        central.terminate = true;
        for (unsigned i = 0; i < 40 && ll.state == CONNECTED; i++)
            exchange();
        CHECK(ll.state == CLOSED && ll.reason == 0x13);
        poll();
        CHECK(ll.state == NOTHING && !driver.event && driver.state == IDLE);
    }
    clean();
    if (test_failures > failures)
        printf("in: %s\n", what);
}

static void refused(const ble_peripheral_config_t *c, ble_core_status_t want)
{
    CHECK_EQ(ble_peripheral_start(&driver, c, &driver_memory, &radio), want);
    CHECK_EQ(hw.kicks + hw.sent, 0);
    CHECK_EQ(hw.foreign, 0);
    if (want != BLE_CORE_BAD_ARGS)
        CHECK(registers_off());
    ble_peripheral_stop(&driver); /* does no harm */
    ble_peripheral_interrupt(&driver);
}

static void starting(void)
{
    ble_peripheral_config_t c = registers_config(&ll);
    registers_reset();
    hw.silent = false; /* somebody else's leftover */
    CHECK_EQ(ble_peripheral_start(&driver, &c, &driver_memory, &radio), BLE_CORE_OK);
    CHECK_EQ(hw.loud, 0);
    /* The fill ended the PHY's word, so this shows the order. */
    CHECK(hw.vouched && !hw.silent);
    CHECK_EQ(radio.lead, 350);
    CHECK_EQ(sizeof driver_memory, 3404);
    CHECK_EQ(BLE_PERIPHERAL_DEAF_US, hw.deaf);
    CHECK_EQ(hw.kicks, 0);
    ble_peripheral_stop(&driver);
    CHECK(registers_off());
    CHECK_EQ(hw.arbiter, 0xa0003202u);

    /* Nobody vouches, or for too much, or for a memory that nobody uses. */
    static const struct {
        size_t knob;
        ble_core_status_t want;
    } BAD[] = {
        {offsetof(registers_t, no_power), BLE_CORE_NO_RADIO},
        {offsetof(registers_t, no_vouch), BLE_CORE_NO_RADIO},
        {offsetof(registers_t, no_fill), BLE_CORE_NO_RADIO},
        {offsetof(registers_t, software_tunes), BLE_CORE_NO_RADIO},
        {offsetof(registers_t, deaf_mapping), BLE_CORE_NOT_MAPPED},
        {offsetof(registers_t, stopped_clock), BLE_CORE_NO_CLOCK},
    };
    for (unsigned i = 0; i < sizeof BAD / sizeof BAD[0]; i++) {
        registers_reset();
        *(bool *)((char *)&hw + BAD[i].knob) = true;
        refused(&c, BAD[i].want);
    }
    registers_reset();
    hw.power = 33;
    refused(&c, BLE_CORE_NO_RADIO);
    registers_reset();
    hw.power = 32;
    CHECK_EQ(ble_peripheral_start(&driver, &c, &driver_memory, &radio), BLE_CORE_OK);
    registers_reset();
    hw.stuck_reset = true;
    CHECK_EQ(ble_peripheral_start(&driver, &c, &driver_memory, &radio), BLE_CORE_NO_RESET);
    CHECK(hw.silent && !hw.kicks);
    registers_reset();
    hw.regs[1]++;
    refused(&c, BLE_CORE_WRONG_CORE);

    /* No timing for sending, or a register that is not one of it. */
    registers_reset();
    c.timing_count = 0;
    refused(&c, BLE_CORE_BAD_ARGS);
    static const ble_core_field_t WRONG[] = {{0x0d0, 1, 1}, {0x100, ~0u, 1}, {0x07c, 1, 1},
                                             {0x0a0, 1, 1}, {0x081, 1, 1}, {0x080, 1, 2}};
    for (unsigned i = 0; i < sizeof WRONG / sizeof WRONG[0]; i++) {
        registers_reset();
        c = registers_config(&ll);
        c.timing = &WRONG[i];
        c.timing_count = 1;
        refused(&c, BLE_CORE_BAD_ARGS);
    }
    c = registers_config(&ll);
    c.vouch = NULL;
    refused(&c, BLE_CORE_BAD_ARGS);
    c = registers_config(&ll);
    c.latency = 5001;
    refused(&c, BLE_CORE_BAD_ARGS);
}

static void advertising(void)
{
    core_packet_t in, out;
    begin();
    CHECK(addressed() && advertise());
    uint32_t last = 0;
    for (unsigned i = 0; i < 9; i++) {
        CHECK(begun(&out));
        CHECK_EQ(out.channel, 37 + i % 3);
        CHECK_EQ(out.time, ll.event.start);
        if (i % 3)
            CHECK_EQ(out.time - last, 1500);
        last = out.time;
        uint8_t pdu[40];
        memcpy(pdu, out.bytes + 4, 11);
        core_whiten(out.channel, pdu, 11);
        CHECK(pdu[0] == 0x60 && pdu[1] == 9 && !memcmp(pdu + 2, ll.address, 6) && !memcmp(pdu + 8, "\2\1\6", 3));
        /* A SCAN_REQ for us, for somebody else, and none. */
        request(&in, 3, core.earliest);
        if (i % 3 == 1) {
            memcpy(pdu, in.bytes + 4, 14);
            core_whiten(hw.channel, pdu, 14);
            pdu[9] ^= 1;
            core_frame(&in, 0x8E89BED6, 0x555555, hw.channel, pdu, 14);
        }
        CHECK_EQ(i % 3 == 2 ? false : core_receive(&core, &in, &out), i % 3 == 0);
        if (i % 3 == 0) {
            CHECK_EQ(out.time, in.time + 8 * (in.size + 1) + 150);
            memcpy(pdu, out.bytes + 4, 11);
            core_whiten(out.channel, pdu, 11);
            CHECK(pdu[0] == 0x44 && !memcmp(pdu + 2, ll.address, 6));
            registers_run(hw.now + 100);
            CHECK(hw.active && !driver.result.received); /* not the link layer's business */
        }
        core_end(&core);
        CHECK_EQ(ll.state, ADVERTISES);
    }
    CHECK_EQ(driver.stats.events, 9);
    clean();
}

/* Every way in which the core may differ from what the notes assume. */
static void variants(void)
{
    static const struct {
        const char *what;
        size_t knob;
    } FLAGS[] = {
        {"advertising events last to their limit", offsetof(registers_t, lingers)},
        {"packets sent again leave no descriptor", offsetof(registers_t, hides_repeats)},
        {"without a buffer nothing counts", offsetof(registers_t, ignores_when_full)},
    };
    begin();
    CHECK(addressed());
    life("as assumed", 0);
    life("loss", 20);
    begin();
    CHECK(addressed());
    central.damage = 15;
    life("damage", 10);
    central.damage = 0;
    for (unsigned i = 0; i < sizeof FLAGS / sizeof FLAGS[0]; i++) {
        begin();
        CHECK(addressed());
        *(bool *)((char *)&hw + FLAGS[i].knob) = true;
        life(FLAGS[i].what, 10);
    }
    begin();
    CHECK(addressed());
    hw.window_unit = 2;
    life("2 us per unit of the window", 10);
    begin();
    CHECK(addressed());
    hw.deaf = 0;
    life("never deaf", 10);

    /* Deaf for T_IFS, the model refuses every packet that answers one of
     * ours. No link comes about. An open one hears a packet only when the
     * window has grown past what the driver allows for, and never a second. */
    begin();
    CHECK(addressed() && advertise());
    hw.deaf = 150;
    CHECK(!join());
    CHECK_EQ(hw.unheard, 10);
    CHECK(link_up());
    hw.deaf = 150;
    central.wanted = 10;
    unsigned events = 0;
    while (events < 50 && central.answered < 10) {
        unsigned before = hw.sent;
        exchange();
        poll();
        CHECK(hw.sent - before <= 1);
        events++;
    }
    CHECK(central.answered < 10 && hw.unheard > 40);
}

/* What goes into the control structure for a window, 100 us of deaf time
 * included: never less than asked at 1 us per unit, as long as that fits, and
 * the form in slots only where the other cannot reach at 2. */
static void windows(void)
{
    static const struct { uint32_t window; uint16_t field; } WANT[] = {
        {40, 140}, {16283, 16383}, {16284, 16383}, {32666, 16383}, {32667, 1 << 15 | 53}, {60000, 1 << 15 | 97}};
    CHECK(link_up());
    CHECK_EQ(driver.state, WAITING);
    ble_radio_event_t e = *driver.event;
    for (unsigned i = 0; i < sizeof WANT / sizeof WANT[0]; i++) {
        CHECK(radio.cancel(&driver, false));
        e.window = WANT[i].window;
        e.start = radio.now(&driver) + 5000;
        radio.start(&driver, &e);
        CHECK_EQ(driver_memory.control[13], WANT[i].field);
        /* The event outlasts the window asked for. */
        CHECK(driver_memory.control[16] * 625u >= 100 + e.window + 846 + 60);
    }
}

/* The core's 28 bits of half slots wrap once a day. */
static void wrap(void)
{
    for (unsigned at = 4; at < 2000; at += 97) { /* start() waits for one tick */
        registers_epoch = 0x10000000u - at;
        begin();
        CHECK(addressed());
        life("the clock wraps", 0);
        CHECK(driver.slots > 0x10000000u && driver.clock < 0x100000);
    }
    registers_epoch = 0;
}

/* The interrupt comes late, or the core misbehaves once. */
static void trouble(void)
{
    static const size_t ONCE[] = {offsetof(registers_t, hang), offsetof(registers_t, skip),
                                  offsetof(registers_t, fault), offsetof(registers_t, forget)};
    for (unsigned k = 0; k < 4; k++)
        for (unsigned when = 1; when < 12; when++) {
            begin();
            CHECK(addressed());
            *(unsigned *)((char *)&hw + ONCE[k]) = when;
            life("trouble once", 0);
            CHECK_EQ(driver.stats.stalled, k != 1);
            CHECK_EQ(driver.stats.missed, k == 1 || k == 3);
            CHECK(!driver.broken);

            /* The reset set the core's clock back: ours goes on, the peer
             * is lost, and the next one finds everything in order. */
            CHECK(link_up());
            exchange();
            hw.restarts_clock = true;
            *(unsigned *)((char *)&hw + ONCE[k]) = when;
            uint32_t before = radio.now(&driver);
            for (unsigned i = 0; i < 200 && ll.state == CONNECTED; i++)
                wait_us(10000);
            CHECK(ll.state == CLOSED && ll.reason == 8);
            CHECK(radio.now(&driver) - before < 1100000);
            CHECK_EQ(driver.stats.stalled, k != 1);
            poll();
            life("after the clock began anew", 0);
        }

    /* Held off for 0 to 40 ms, once per event. No event is given to the core too late. */
    for (unsigned late = 0; late < 80000; late += 1777) {
        CHECK(link_up());
        for (unsigned i = 0; i < 6; i++)
            exchange();
        hw.latency = late;
        hw.stalls = true;
        wait_us(35000);
        hw.latency = 6;
        hw.stalls = false;
        unsigned ran = driver.stats.events;
        for (unsigned i = 0; i < 8; i++)
            exchange();
        CHECK(driver.stats.events >= ran + 6);
        CHECK_EQ(ll.state, CONNECTED);
        CHECK_EQ(hw.late, 0);
        CHECK(late < 60 ? !driver.stats.missed : driver.stats.missed < 5);
        clean();
    }

    /* The core does not come back: silence, and the task hears of it. */
    CHECK(link_up());
    exchange();
    hw.hang = 1;
    hw.wrong_core = true;
    unsigned told = core.notified;
    exchange();
    wait_us(100000);
    CHECK(driver.broken && core.notified > told);
    CHECK(hw.silent && !hw.vouched);
    unsigned sent = hw.sent;
    CHECK(!radio.cancel(&driver, false));
    CHECK(radio.cancel(&driver, true));
    wait_us(2000000);
    CHECK_EQ(hw.sent, sent);
    ble_peripheral_stop(&driver);
    CHECK(registers_off());

    /* A write past a buffer ends the link. */
    CHECK(link_up());
    central.wanted = 1;
    hw.overrun = true;
    exchange();
    CHECK_EQ(driver.stats.overrun, 1);
    CHECK(ll.state == CLOSED);
}

/* The PHY takes its word back while the next event waits in software: none
 * is given to the core any more. One that the core has already, 175 us
 * before its start at the earliest, only the PHY's own hold can stop. */
static void power_gone(void)
{
    for (unsigned way = 0; way < 2; way++) {
        CHECK(link_up());
        for (unsigned i = 0; i < 5; i++)
            exchange();
        if (way)
            hw.power = 33;
        else
            hw.no_power = true;
        CHECK_EQ(driver.state, WAITING);
        unsigned sent = hw.sent;
        for (unsigned i = 0; i < 60 && ll.state == CONNECTED; i++)
            wait_us(30000);
        CHECK_EQ(hw.sent, sent);
        CHECK(ll.state == CLOSED && ll.reason == 8);
        CHECK(driver.stats.refused > 10 && driver.stats.refused == driver.stats.missed);
        clean();
    }
}

/* The worst moment: every half us from before an event to after it. */
static void shell_stops(void) { ble_peripheral_stop(&driver); }
static void turn_off(void)
{
    CHECK(controller.set_advertising_enable(controller.context, false));
    /* A CONNECT_IND may have come first: then the link's event stays. */
    CHECK(ll.state == CONNECTED || (!driver.event && !hw.scheduled && !hw.armed));
}
static void hang_up(void) { CHECK(controller.disconnect(controller.context, BLE_LL_HANDLE, 0x13)); }
static void type(void)
{
    static const uint8_t DATA[5] = {1, 0, 4, 0, 9};
    CHECK(controller.acl_send(controller.context, BLE_LL_HANDLE, BLE_ACL_FIRST, DATA, 5));
}

static void silent_forever(void)
{
    CHECK(registers_off() && !driver.event && driver.state == OFF);
    CHECK_EQ(hw.cut, 0);
    unsigned sent = hw.sent, kicks = hw.kicks;
    /* The link layer does not know yet and goes on. */
    poll();
    if (ll.state == CONNECTED) {
        type();
        hang_up();
    }
    wait_us(3000000);
    CHECK_EQ(hw.sent, sent);
    CHECK_EQ(hw.kicks, kicks);
    CHECK(registers_off());
}

static void moments(void)
{
    core_packet_t in, out;
    unsigned cut = 0;
    /* Advertising. The peer asks with a SCAN_REQ, connects or is silent. */
    for (unsigned peer = 0; peer < 3; peer++)
        for (unsigned stop = 0; stop < 2; stop++)
            for (unsigned at = 0; at < 3600; at += 5) {
                int failures = test_failures;
                begin();
                CHECK(addressed() && advertise());
                hw.ignores_abort = at % 2;
                hw.moment = hw.now + at;
                hw.act = stop ? shell_stops : turn_off;
                if (begun(&out) && hw.active) {
                    request(&in, peer ? 5 : 3, core.earliest);
                    if (peer < 2)
                        core_receive(&core, &in, &out);
                }
                cut += hw.act == NULL && driver.stats.events == 0;
                wait_us(2000);
                CHECK(!hw.act);
                if (stop) {
                    silent_forever();
                } else if (ll.state == CONNECTED) {
                    CHECK(peer == 1);
                } else {
                    unsigned sent = hw.sent;
                    CHECK_EQ(ll.state, NOTHING);
                    CHECK_EQ(driver.state, IDLE);
                    wait_us(100000);
                    CHECK_EQ(hw.sent, sent);
                    CHECK(advertise() && join());
                }
                clean();
                if (test_failures > failures) {
                    printf("advertising: peer %u, stop %u, moment %u\n", peer, stop, at);
                    return;
                }
            }
    CHECK(cut > 1000);

    /* A connection event with several packets, then what follows. */
    static void (*const ACTS[])(void) = {hang_up, shell_stops, type};
    for (unsigned act = 0; act < 3; act++)
        for (unsigned at = 0; at < 70000; at += at < 8000 ? 7 : 401) {
            int failures = test_failures;
            CHECK(link_up());
            for (unsigned i = 0; i < 3; i++)
                exchange();
            /* From 1 ms before the next event on. */
            uint64_t start = hw.now + 2ull * (driver.event->start - core.clock);
            registers_run(start - 2000);
            central.wanted += 4;
            hw.moment = hw.now + at;
            hw.act = ACTS[act];
            for (unsigned i = 0; i < 12 && ll.state == CONNECTED && driver.state != OFF; i++) {
                exchange();
                if (driver.state != OFF)
                    poll();
            }
            CHECK(!hw.act);
            if (act == 1) {
                silent_forever();
            } else if (act == 0) {
                CHECK(ll.state != CONNECTED && ll.reason == 0x16);
                poll();
                CHECK(advertise() && join());
                central.wanted = 3;
                for (unsigned i = 0; i < 6; i++)
                    exchange();
                CHECK_EQ(central.answered, 3);
            } else {
                CHECK_EQ(ll.state, CONNECTED);
                CHECK_EQ(central.answered, 4);
                CHECK_EQ(ll.queued, 0);
            }
            clean();
            if (test_failures > failures) {
                printf("connection: act %u, moment %u\n", act, at);
                return;
            }
        }
}

/* cancel() as radio.h promises it: after it nothing is programmed and no
 * ble_ll_done() comes, even if the link layer would like to go on. */
static void cancelled(void)
{
    core_packet_t out;
    begin();
    CHECK(addressed() && advertise());
    CHECK(begun(&out));
    CHECK(!radio.cancel(&driver, false));
    CHECK(radio.cancel(&driver, true));
    CHECK(!driver.event && driver.state == IDLE);
    unsigned kicks = hw.kicks;
    wait_us(100000);
    CHECK_EQ(hw.kicks, kicks);

    /* In the moment between a kick too late and its report. */
    for (unsigned wait = 0; wait < 2; wait++) {
        begin();
        CHECK(addressed() && advertise());
        hw.latency = 20000;
        for (unsigned i = 0; i < 100000 && driver.state != MISSED; i++)
            registers_run(hw.now + 1);
        CHECK_EQ(driver.state, MISSED);
        CHECK(radio.cancel(&driver, wait));
        CHECK(!driver.event && driver.state == IDLE);
        wait_us(100000);
        CHECK_EQ(hw.kicks, 0);
        clean();
    }
}

/* The peer goes silent at any packet of an event: supervision ends the link,
 * also while something is waiting to be sent. */
static void supervision(void)
{
    for (unsigned waiting = 0; waiting < 2; waiting++)
        for (unsigned loss = 0; loss < 101; loss += 25) {
            CHECK(link_up());
            for (unsigned i = 0; i < 4; i++)
                exchange();
            central.wanted += 3;
            central.loss = loss;
            exchange();
            if (ll.state == CONNECTED && waiting)
                type();
            uint32_t from = core.clock;
            for (unsigned i = 0; i < 200 && ll.state == CONNECTED; i++)
                wait_us(10000);
            CHECK(ll.state == CLOSED && ll.reason == 8);
            CHECK(core.clock - from < 1100000);
            CHECK(!driver.event && driver.state == IDLE);
            poll();
            CHECK(advertise() && join());
            clean();
        }
}

/* The old link ends with PDUs nobody took. The next one must not see
 * them, and a CONNECT_IND in its last event is nothing to it. */
static void old_and_new(void)
{
    core_packet_t in, out;
    CHECK(link_up());
    for (unsigned i = 0; i < 3; i++)
        exchange();
    central.wanted += 14; /* no poll(): the ring keeps some of them */
    for (unsigned i = 0; i < 3; i++)
        exchange();
    CHECK(driver.pending > 0);
    int32_t ahead = (int32_t)(driver.event->start - core.clock);
    registers_run(hw.now + 2ull * (uint32_t)ahead);
    request(&in, 5, core.clock + 20);
    CHECK(!core_receive(&core, &in, &out));
    CHECK_EQ(ll.state, CONNECTED);
    for (unsigned i = 0; i < 200 && ll.state == CONNECTED; i++)
        wait_us(10000); /* the peer is gone */
    CHECK_EQ(ll.reason, 8);
    unsigned waiting = driver.pending;
    CHECK(waiting > 0);
    poll();
    CHECK(advertise());
    CHECK_EQ(driver.pending, 0);
    CHECK(join());
    for (unsigned i = 0; i < 4; i++)
        exchange();
    CHECK_EQ(central.answered, 0);
    central.wanted = 6;
    for (unsigned i = 0; i < 8; i++) {
        exchange();
        poll();
    }
    CHECK_EQ(central.answered, 6);
    clean();
}

/* A CONNECT_IND at any time in the event that ends the old link: the core
 * looks for the link's access address and the driver has no PDU of
 * advertising in hand, so nothing comes of it, and the next one counts. */
static void request_in_last_event(void)
{
    for (unsigned at = 0; at < 1300; at += 13) {
        core_packet_t in, out;
        CHECK(link_up());
        for (unsigned i = 0; i < 3; i++)
            exchange();
        hang_up();
        exchange(); /* takes LL_TERMINATE_IND, and acknowledges it in the next */
        if (ll.state == CONNECTED && driver.event) {
            registers_run(hw.now + 2ull * (driver.event->start - core.clock + at));
            if (hw.active) {
                request(&in, 5, core.clock);
                CHECK(!core_receive(&core, &in, &out));
            }
            core_end(&core);
        }
        CHECK(ll.state != NOTHING && ll.state != ADVERTISES);
        for (unsigned i = 0; i < 40 && ll.state == CONNECTED; i++)
            exchange();
        CHECK(ll.state == CLOSED && ll.reason == 0x16);
        poll();
        CHECK(advertise() && join());
        exchange();
        CHECK_EQ(ll.state, CONNECTED);
        clean();
    }
}

/* All buffers full and an event that hangs: what the peer believes
 * delivered survives the reset. */
static void kept(void)
{
    CHECK(link_up());
    for (unsigned i = 0; i < 3; i++)
        exchange();
    central.wanted += 14;
    for (unsigned i = 0; i < 2; i++)
        exchange();
    CHECK(driver.pending > 0);
    hw.hang = 1;
    exchange();
    CHECK_EQ(driver.stats.stalled, 1);
    for (unsigned i = 0; i < 40; i++) {
        exchange();
        poll();
    }
    CHECK_EQ(ll.state, CONNECTED);
    CHECK_EQ(central.answered, 14);
    clean();
}

/* The same, but the core itself never ends an event once its buffers are
 * full. The driver's time limit must carry the link through, while the host's
 * task sleeps and after it. */
static void full_without_end(void)
{
    for (unsigned asleep = 1; asleep < 8; asleep++) {
        CHECK(link_up());
        for (unsigned i = 0; i < 3; i++)
            exchange();
        hw.wedges_when_full = true;
        central.wanted += 40;
        for (unsigned i = 0; i < asleep; i++)
            exchange();
        CHECK(driver.stats.stalled > 0);
        for (unsigned i = 0; i < 120 && central.answered < 40; i++) {
            exchange();
            poll();
        }
        CHECK_EQ(ll.state, CONNECTED);
        CHECK_EQ(central.answered, 40);
        CHECK(!driver.broken);
        clean();
    }
}

/* The host's task sleeps for three supervision timeouts with every buffer
 * full. The peer is there, so the link stays, and nothing is lost. When the peer
 * goes too, it ends in time. */
static void asleep(void)
{
    for (unsigned way = 0; way < 6; way++) {
        CHECK(link_up());
        hw.wedges_when_full = way % 2;
        central.loss = way / 2 * 10;
        central.wanted = 40;
        for (unsigned i = 0; i < 100 && ll.state == CONNECTED; i++)
            exchange();
        CHECK_EQ(ll.state, CONNECTED);
        CHECK_EQ(driver.pending, BLE_PERIPHERAL_BUFFERS);
        for (unsigned i = 0; i < 200 && central.answered < 40; i++) {
            exchange();
            poll();
        }
        CHECK_EQ(central.answered, 40);
        central.wanted += 40;
        central.loss = 0;
        for (unsigned i = 0; i < 20; i++)
            exchange();
        CHECK_EQ(driver.pending, BLE_PERIPHERAL_BUFFERS);
        /* Our empty PDU stays unacknowledged through a silent event. */
        CHECK_EQ(ll.link.last, 1);
        uint32_t from = core.clock;
        wait_us(65000);
        CHECK_EQ(ll.link.last, 1);
        for (unsigned i = 0; i < 200 && ll.state == CONNECTED; i++)
            wait_us(10000);
        CHECK(ll.state == CLOSED && ll.reason == 8 && core.clock - from < 1100000);
        clean();
    }
}

int main(void)
{
    starting();
    advertising();
    variants();
    windows();
    wrap();
    trouble();
    power_gone();
    cancelled();
    supervision();
    old_and_new();
    request_in_last_event();
    kept();
    full_without_end();
    asleep();
    moments();
    TEST_END();
}
