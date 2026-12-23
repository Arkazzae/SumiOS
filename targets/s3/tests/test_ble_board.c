/* The start of Bluetooth's radio, ble/board.c, and its data block. The PHY and
 * the driver are stand-ins that keep a record of the order of things. */
#include "test.h"
#include "../ble/board.h"
#include <string.h>
#include <unistd.h>

enum { BB_CFG = 0x6002600Cu, RX_CONTROL = 0x60033084u, SYSCLK = 0x600C0060u, CPU_PERIOD = 0x600C0010u };

static s3_ble_memory_t memory;
static ble_radio_t radio;
static struct {
    char log[200];
    uint32_t now, bb, rx, sysclk, period;
    phy_status_t phy, fill;
    ble_core_status_t core;
    bool stubborn, refuse, attached, on;
    unsigned touched, strongest;
    void (*handler)(void *);
    void *context;
} hw;

#define CHECK_STR(got, want) CHECK(!strcmp(got, want))

static void note(const char *what)
{
    size_t have = strlen(hw.log);
    snprintf(hw.log + have, sizeof hw.log - have, "%s ", what);
}

/* ---- The chip ---- */

static uint32_t rd(void *context, uint32_t a)
{
    (void)context;
    hw.now += 40;
    switch (a) {
    case SYSCLK: return hw.sysclk;
    case CPU_PERIOD: return hw.period;
    case BB_CFG: return hw.bb;
    case RX_CONTROL: return hw.rx;
    }
    ++hw.touched;
    return 0;
}

static void wr(void *context, uint32_t a, uint32_t v)
{
    (void)context;
    hw.now += 40;
    ++hw.touched;
    if (a == BB_CFG) {
        CHECK(!(v & 2) || !(hw.rx >> 31)); /* never while the Wi-Fi MAC listens */
        hw.bb = v;
    } else if (a == RX_CONTROL && !hw.stubborn) {
        hw.rx = v;
    }
}

static uint32_t cycles(void *context)
{
    (void)context;
    return hw.now += 200;
}

void s3_ble_attach(void *stack, size_t size, void (*handler)(void *), void *context)
{
    CHECK(stack == memory.stack && size == S3_BLE_STACK);
    CHECK(!s3_fiber_self()); /* its stack is the fiber's */
    note("attach");
    hw.attached = true;
    hw.handler = handler;
    hw.context = context;
}

void s3_ble_detach(void)
{
    note("detach");
    hw.attached = false;
}

uint32_t s3_ble_hold(void) { return 7; }
void s3_ble_release(uint32_t held) { CHECK_EQ(held, 7); }

/* ---- The PHY ---- */

phy_status_t phy_start(phy_t *phy, const phy_config_t *config, unsigned channel)
{
    CHECK(channel >= 1 && channel <= 13);
    *phy = (phy_t){.config = *config};
    note("phy");
    config->io->delay_us(config->context, 9000);
    config->io->write(config->context, BB_CFG, hw.bb | 2);
    for (unsigned i = 0; i < 20000; ++i)
        config->io->read(config->context, 0x6001C000u); /* far into a poll */
    return hw.phy;
}

phy_status_t phy_hop_fill(phy_t *phy, unsigned first, unsigned last, unsigned step)
{
    (void)phy;
    note("fill");
    /* What the 40 channels send on, and 2 MHz above for what they receive. */
    CHECK(first <= 2402 && last >= 2482 && step == 2);
    return hw.fill;
}

void phy_stop(phy_t *phy)
{
    CHECK(phy->config.io);
    note("phy-off");
}

static bool release(phy_t *phy)
{
    CHECK(phy == &memory.phy);
    note("release");
    return !hw.refuse;
}

static void hold(phy_t *phy)
{
    CHECK(phy == &memory.phy);
    note("hold");
}

/* ---- The driver ---- */

ble_core_status_t ble_peripheral_start(ble_peripheral_t *p, const ble_peripheral_config_t *c,
                                       ble_peripheral_memory_t *m, ble_radio_t *r)
{
    CHECK(p == &memory.driver && m == &memory.core && c->ll == &memory.ll && s3_fiber_self());
    CHECK(c->latency >= 300 && c->latency <= 5000 && c->ppm >= 20);
    p->config = *c;
    note("driver");
    c->silence(c->context);
    c->restore(c->context, c->hold(c->context));
    if (!c->fill(c->context) || !c->vouch(c->context))
        return BLE_CORE_NO_RADIO;
    for (unsigned mhz = 2402; mhz <= 2480; mhz += 2) {
        int power = c->power(c->context, mhz, c->gain);
        CHECK(power > BLE_PERIPHERAL_NO_POWER && power <= BLE_PERIPHERAL_CEILING);
        if (power > (int)hw.strongest)
            hw.strongest = (unsigned)power;
    }
    if (hw.core == BLE_CORE_OK) {
        *r = (ble_radio_t){.context = p};
        hw.on = p->on = true;
    }
    return hw.core;
}

void ble_peripheral_interrupt(ble_peripheral_t *p)
{
    note("interrupt");
    p->config.notify(p->config.context);
}

void ble_peripheral_stop(ble_peripheral_t *p)
{
    CHECK(!hw.attached);
    if (p->on)
        note("driver-off");
    hw.on = p->on = false;
}

/* ---- The tests ---- */

/* Made up. */
static ble_tx_data_t some(void)
{
    return (ble_tx_data_t){
        .timing = {{0x080, 0xff, 0x11}}, .timing_count = 1, .gain = 5,
        .point = {{2402, 8}, {2426, 12}, {2440, 4}, {2480, -8}}, .points = 4,
        .release = release, .hold = hold,
    };
}

static ble_tx_data_t data;

static void fresh(const ble_tx_data_t *d)
{
    memset(&hw, 0, sizeof hw);
    memset(&memory, 0xee, sizeof memory);
    hw.rx = 1u << 31;
    hw.sysclk = 0x400;
    hw.period = 6; /* 240 MHz */
    s3_ble_radio_init(&(s3_ble_port_t){.read = rd, .write = wr, .cycles = cycles, .data = d});
}

static int start(unsigned *turns)
{
    int up;
    *turns = 0;
    do {
        up = s3_ble_radio_start(&memory, &radio, 0);
        ++*turns;
    } while (!up && *turns < 1000);
    return up;
}

static void test_empty(void)
{
    unsigned turns;
    CHECK(!ble_tx_complete(&ble_tx_data));
    for (unsigned mhz = 2400; mhz <= 2484; ++mhz)
        CHECK_EQ(ble_tx_power(&ble_tx_data, mhz, ble_tx_data.gain), BLE_PERIPHERAL_NO_POWER);
    fresh(NULL);
    CHECK_EQ(start(&turns), -1);
    CHECK_EQ(s3_ble_radio_facts()->error, S3_BLE_NO_DATA);
    CHECK(turns == 1 && !hw.touched && !hw.log[0]);
    s3_ble_radio_stop();
    CHECK(!hw.touched && !hw.log[0]);
}

static void test_data(void)
{
    ble_tx_data_t d = some();
    CHECK(ble_tx_complete(&d));
    CHECK_EQ(ble_tx_power(&d, 2402, 5), 8);
    CHECK_EQ(ble_tx_power(&d, 2404, 5), 12); /* the higher side */
    CHECK_EQ(ble_tx_power(&d, 2430, 5), 12);
    CHECK_EQ(ble_tx_power(&d, 2478, 5), 4);
    CHECK_EQ(ble_tx_power(&d, 2480, 5), -8);
    CHECK_EQ(ble_tx_power(&d, 2400, 5), BLE_PERIPHERAL_NO_POWER);
    CHECK_EQ(ble_tx_power(&d, 2482, 5), BLE_PERIPHERAL_NO_POWER);
    CHECK_EQ(ble_tx_power(&d, 2402, 6), BLE_PERIPHERAL_NO_POWER);
    struct { const char *what; ble_tx_data_t d; } bad[10];
    for (unsigned i = 0; i < 10; ++i)
        bad[i].d = some();
    bad[0].what = "no timing", bad[0].d.timing_count = 0;
    bad[1].what = "no release", bad[1].d.release = NULL;
    bad[2].what = "no hold", bad[2].d.hold = NULL;
    bad[3].what = "no data channel", bad[3].d.point[2] = bad[3].d.point[3], bad[3].d.points = 3;
    bad[4].what = "2402 missing", bad[4].d.point[0].mhz = 2404;
    bad[5].what = "2426 missing", bad[5].d.point[1].mhz = 2428;
    bad[6].what = "2480 missing", bad[6].d.point[3].mhz = 2478;
    bad[7].what = "out of order", bad[7].d.point[2].mhz = 2426;
    bad[8].what = "too strong", bad[8].d.point[2].eirp = BLE_PERIPHERAL_CEILING + 1;
    bad[9].what = "too many", bad[9].d.points = BLE_TX_POINTS + 1;
    for (unsigned i = 0; i < 10; ++i)
        if (ble_tx_complete(&bad[i].d) || ble_tx_power(&bad[i].d, 2426, 5) != BLE_PERIPHERAL_NO_POWER) {
            printf("accepted: %s\n", bad[i].what);
            ++test_failures;
        }
}

static void test_start(void)
{
    unsigned turns;
    data = some();
    fresh(&data);
    CHECK_EQ(start(&turns), 1);
    CHECK_STR(hw.log, "phy driver hold fill release attach ");
    CHECK(turns > 4 && turns == s3_ble_radio_facts()->slices);
    CHECK(s3_ble_radio_facts()->longest < 2 * S3_BLE_SLICE_US);
    CHECK(!(hw.rx >> 31) && hw.bb & 2 && hw.strongest == 12);
    CHECK_EQ(s3_ble_radio_start(&memory, &radio, 0), 1); /* it is on */
    CHECK(!s3_ble_radio_told());
    hw.handler(hw.context);
    CHECK(s3_ble_radio_told() && !s3_ble_radio_told());
    CHECK(!s3_ble_radio_broken());
    memory.driver.broken = true;
    CHECK(s3_ble_radio_broken());
    hw.log[0] = 0;
    s3_ble_radio_stop();
    CHECK_STR(hw.log, "detach driver-off hold phy-off ");
    CHECK(!(hw.bb & 2) && !hw.on && !s3_ble_radio_broken());
    hw.log[0] = 0;
    s3_ble_radio_stop();
    CHECK_STR(hw.log, "");
    CHECK_EQ(start(&turns), 1); /* and again */
    s3_ble_radio_stop();
}

static void test_failed_starts(void)
{
    unsigned turns;
    data = some();
    fresh(&data);
    hw.sysclk = 0; /* from the crystal */
    CHECK_EQ(start(&turns), -1);
    CHECK(s3_ble_radio_facts()->error == S3_BLE_BAD_CLOCK && !hw.touched);

    fresh(&data);
    hw.phy = PHY_NO_LOCK;
    CHECK_EQ(start(&turns), -1);
    CHECK_STR(hw.log, "phy hold phy-off ");
    CHECK(s3_ble_radio_facts()->error == S3_BLE_PHY && s3_ble_radio_facts()->phy == PHY_NO_LOCK && !(hw.bb & 2));

    fresh(&data);
    hw.stubborn = true;
    CHECK_EQ(start(&turns), -1);
    CHECK(s3_ble_radio_facts()->error == S3_BLE_NOT_QUIET && !(hw.bb & 2) && !strstr(hw.log, "driver"));

    fresh(&data);
    hw.fill = PHY_NO_HOP;
    CHECK_EQ(start(&turns), -1);
    CHECK_STR(hw.log, "phy driver hold fill hold phy-off ");
    CHECK(s3_ble_radio_facts()->error == S3_BLE_CORE && s3_ble_radio_facts()->phy == PHY_NO_HOP);

    fresh(&data);
    hw.refuse = true;
    CHECK_EQ(start(&turns), -1);
    CHECK_STR(hw.log, "phy driver hold fill release hold phy-off ");

    fresh(&data);
    hw.core = BLE_CORE_WRONG_CORE;
    CHECK_EQ(start(&turns), -1);
    CHECK(s3_ble_radio_facts()->core == BLE_CORE_WRONG_CORE && !hw.attached);

    /* Unmeasured is a word about one Wi-Fi channel, not about the PHY. */
    fresh(&data);
    hw.phy = PHY_UNMEASURED;
    CHECK_EQ(start(&turns), 1);
    s3_ble_radio_stop();
}

/* A stop after every number of turns ends the fiber and the PHY. */
static void test_stop_in_a_start(void)
{
    unsigned turns;
    data = some();
    fresh(&data);
    CHECK_EQ(start(&turns), 1);
    s3_ble_radio_stop();
    for (unsigned stop = 1; stop < turns; ++stop) {
        fresh(&data);
        for (unsigned i = 0; i < stop; ++i)
            CHECK_EQ(s3_ble_radio_start(&memory, &radio, 0), 0);
        s3_ble_radio_stop();
        CHECK(memory.fiber.state == S3_FIBER_DONE && !hw.attached && !hw.on && !(hw.bb & 2));
        CHECK_STR(hw.log + strlen(hw.log) - 13, "hold phy-off ");
    }
}

int main(void)
{
    alarm(60); /* a fiber that nobody ends must fail the test, not hang it */
    test_empty();
    test_data();
    test_start();
    test_failed_starts();
    test_stop_in_a_start();
    TEST_END();
}
