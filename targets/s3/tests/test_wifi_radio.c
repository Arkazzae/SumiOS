/* wifi/radio.c with the real PHY code and MAC driver, against two register
 * models: the PHY's from test_phy.c and a small MAC with its receive DMA.
 * The model writes to memory whenever the chip could, and counts every
 * moment at which the chip could answer a frame.
 *
 * Built a second time with S3_WIFI_TX, where the model has a queue that
 * reports a frame as acknowledged. mac_tx.c has its own tests. */
int phy_tests(void);
#define main phy_tests
#include "test_phy.c"
#undef main
#include "../wifi/radio.h"

enum {
    DEVICE = 0x3fca0000, MHZ = 80, BB = 0x6002600Cu, RST = 0x60026018u,
    CLOCKS = 0x60026014u, FILL = 0xc3,
};

#define ram s3_wifi_model_memory /* test_wifi_system.c shares it with wifi/system.c */
_Alignas(16) uint8_t ram[64 * 1024];
static struct {
    uint32_t regs[0x1000 / 4];
    uint32_t cur, last;
    bool held;            /* in reset */
    bool stuck_filter, stuck_rx, never_ready;
    unsigned loud, dropped, transmit;
    uint32_t now;         /* cycles */
    bool stuck_later;     /* the filter fails after the first reset */
    unsigned resets;
    unsigned access;      /* cycles of a register access */
    unsigned bus_polls, bus; /* reads that find an analog command busy */
    unsigned awake;       /* retunes under a MAC that receives */
    unsigned launched, launched_size;
    uint8_t launched_from[6];
} hw;
static s3_radio_t r;
static uint32_t theirs;
static s3_wifi_radio_t radio;

static struct {
    unsigned count, channel, size;
    uint8_t tag;
    unsigned on[14];
} got;

void s3_wifi_receive(const uint8_t *frame, unsigned size, int rssi, unsigned channel, bool decrypted)
{
    CHECK(!decrypted);
    CHECK_EQ(rssi, -40);
    got.count++;
    got.channel = channel;
    got.size = size;
    got.tag = frame[24];
    got.on[channel]++;
}

static bool baseband(void)
{
    return peek(BB) & 2;
}

static bool open(void)
{
    for (unsigned i = 0; i < 4; i++)
        if ((hw.regs[(0x064 + 8 * i) / 4] | hw.regs[(0x024 + 8 * i) / 4]) & 1u << 16)
            return true;
    return false;
}

static uint32_t chip_read(void *context, uint32_t a)
{
    CHECK(context == &hw);
    hw.now += hw.access;
    if (a - WIFI_MAC_BASE < sizeof hw.regs)
        return a == WIFI_MAC_BASE + 0x08c ? hw.cur : hw.regs[(a - WIFI_MAC_BASE) / 4];
    bool busy = (a == ANALOG_HOST0 || a == ANALOG_HOST1) && hw.bus;
    hw.bus -= busy;
    return reg_read(NULL, a) | (busy ? ANALOG_BUSY : 0);
}

static void chip_write(void *context, uint32_t a, uint32_t v)
{
    CHECK(context == &hw);
    hw.now += hw.access;
    unsigned o = a - WIFI_MAC_BASE;
    if (a >= WIFI_MAC_BASE && o < sizeof hw.regs) {
        if (hw.held)
            return;
        /* Queues, response rates, own addresses and the cipher engine. */
        hw.transmit += (o >= 0x040 && o < 0x064) || (o >= 0x400 && o < 0x450) || o >= 0xca4;
        hw.transmit -= o == 0xd14;
        if (hw.stuck_filter && o == 0x064)
            v |= 1u << 16;
        if (o == 0x088)
            hw.cur = v;
        if (o == 0xd14 && v & 2 && !hw.never_ready)
            v |= 1;
        if (o == 0x084 && v & 1) {
            v &= ~1u;
            if (!hw.cur && hw.last)
                hw.cur = ((wifi_mac_desc_t *)(void *)(ram + (hw.last - DEVICE)))->next;
        }
        if (o == 0x084 && hw.stuck_rx)
            v |= 1u << 31;
#if S3_WIFI_TX
        if (o == 0xd08 && v >> 30 == 3) {
            const wifi_mac_desc_t *d = (void *)(ram + ((v & 0xfffff) - (DEVICE & 0xfffff)));
            hw.launched++;
            hw.launched_size = d->word >> 12 & 0xfff;
            memcpy(hw.launched_from, ram + (d->buffer - DEVICE) + 10, 6);
        }
        if (o == 0xcac)                    /* clears what 0xcb0 reports */
            hw.regs[0xcb0 / 4] &= ~v;
#endif
        hw.regs[o / 4] = v;
        if ((o >= 0x064 && o < 0x084) || (o >= 0x024 && o < 0x044))
            *slot(a) = v;                  /* the PHY's model looks as well */
    } else {
        if (a == RST && !(v & 4) && peek(RST) & 4) {
            /* Out of reset: receiving on, a stale base, filter 0 of both banks open. */
            memset(hw.regs, 0, sizeof hw.regs);
            hw.regs[0x084 / 4] = 1u << 31;
            hw.regs[0x064 / 4] = hw.regs[0x024 / 4] = 0x1ffff;
            hw.cur = DEVICE + 64;
            hw.resets++;
            hw.stuck_filter |= hw.stuck_later;
        }
        if (a == ANALOG_HOST0 || a == ANALOG_HOST1)
            hw.bus = hw.bus_polls;
        if (a == 0x6000E0C4u && v >> 8 & 1)
            hw.awake += baseband() && hw.regs[0x084 / 4] >> 31 && !(hw.regs[0xca0 / 4] & 0x1000);
        reg_write(NULL, a, v);
        hw.held = peek(RST) & 4;
        if (a == 0x60006110u || a == 0x6000610Cu || a == BB)
            hw.loud += baseband() && ((peek(0x60006110u) >> 10 & 3) != 2 || peek(0x6000610Cu) & 0x14);
    }
    hw.loud += baseband() && !hw.held && open();
}

static uint32_t chip_cycles(void *context)
{
    (void)context;
    return hw.now += 10;
}

static uint32_t chip_address(void *context, const void *p)
{
    (void)context;
    CHECK((const uint8_t *)p >= ram && (const uint8_t *)p < ram + sizeof ram);
    return DEVICE + (uint32_t)((const uint8_t *)p - ram);
}

static uint32_t chip_ms(void *context)
{
    (void)context;
    return hw.now / (MHZ * 1000);
}

/* A frame on the air on a channel. The chip stores it if it can. */
static bool air(unsigned channel, uint8_t tag, unsigned size)
{
    unsigned mhz = 2400 + (peek(0x6000E170u) >> 17 & 0x7f);
    if (hw.held || !baseband() || !(hw.regs[0x084 / 4] >> 31) || hw.regs[0xca0 / 4] & 0x1000 ||
        mhz != 2407 + 5 * channel)
        return false;
    wifi_mac_desc_t *d = hw.cur ? (void *)(ram + (hw.cur - DEVICE)) : NULL;
    if (!d || d->word & 1u << 30) {
        hw.dropped++;
        return false;
    }
    uint8_t *b = ram + (d->buffer - DEVICE);
    memset(b, 0, 48 + size);
    b[0] = (uint8_t)-40;
    b[44] = (uint8_t)(size + 4);
    b[45] = (uint8_t)((size + 4) >> 8);
    b[48] = 0x80;
    b[48 + 24] = tag;
    d->word = 1u << 31 | 1u << 30 | (48 + size + 4) << 12 | 1600;
    hw.last = hw.cur;
    hw.cur = d->next;
    return true;
}

#if S3_WIFI_TX
static int power = 8;
static int chip_power(void *context, unsigned channel, unsigned rate)
{
    (void)channel;
    (void)rate;
    CHECK(context == &r);
    return power;
}

static void chip_delay(void *context, unsigned us)
{
    CHECK(context == &r);
    hw.now += us * MHZ;
}

static const wifi_tx_config_t TX = {.power = chip_power, .power_cap = 20, .delay_us = chip_delay, .tries = 2};
static const wifi_tx_run_t RUN = {.frames = 20, .per_second = 20, .milliseconds = 60000};
static const wifi_tx_run_t *run;
#endif

static void fresh(void)
{
    reset_model();
    memset(&hw, 0, sizeof hw);
    hw.access = 160;
    memset(&got, 0, sizeof got);
    memset(ram, FILL, sizeof ram);
    theirs = 0;
    *slot(0x600C0060u) = 1u << 10;         /* from the PLL, 80 MHz */
    *slot(BB) = 2;                         /* left on by somebody */
    hw.regs[0x084 / 4] = 1u << 31;
    hw.regs[0x064 / 4] = hw.regs[0x024 / 4] = 0x1ffff;
    const s3_radio_port_t port = {
        .context = &hw, .read = chip_read, .write = chip_write, .cycles = chip_cycles,
        .address = chip_address, .milliseconds = chip_ms, .mac = {2, 0, 0, 0, 0, 9},
#if S3_WIFI_TX
        .tx = &TX, .run = run,
#endif
    };
    s3_radio_init(&r, &port, &radio);
    CHECK(radio.memory <= sizeof ram);
}

/* What another task does between two slices: it uses the analog bus, and
 * flips a bit of its own in registers the PHY code also changes. The PHY
 * must never put back an old one. */
static const uint32_t SHARED[] = {CLOCKS, 0x60008850u, ANALOG_ENABLE};
static const uint32_t THEIRS[] = {1u << 29, 1u << 30, 1u << 30};
static void others(void)
{
    CHECK_EQ(hw.bus, 0);                   /* no command is on its way */
    for (unsigned i = 0; i < 3; i++) {
        CHECK_EQ(peek(SHARED[i]) & THEIRS[i], theirs & THEIRS[i]);
        *slot(SHARED[i]) ^= THEIRS[i];
    }
    theirs = ~theirs;
    *slot(ANALOG_HOST0) = 0x04000169;
    *slot(ANALOG_GATE) = ~(1u << 18);
}

static int bring_up(unsigned *turns)
{
    for (*turns = 1; *turns < 1000; ++*turns) {
        int up = radio.start(radio.driver.context, ram, radio.memory);
        if (up)
            return up;
        CHECK(!baseband() || !open());
        others();
        hw.now += MHZ * 2000;
    }
    return -2;
}

static void check_off(void)
{
    /* Whatever flies, nothing reaches the memory. */
    static uint8_t before[sizeof ram];
    CHECK(hw.held);
    CHECK(!baseband());
    CHECK(!radio.ready(radio.driver.context));
    memcpy(before, ram, sizeof ram);
    for (unsigned c = 1; c <= 13; c++)
        CHECK(!air(c, 1, 100));
    unsigned count = got.count;
    CHECK_EQ(radio.poll(radio.driver.context, 8), 0);
    radio.driver.set_channel(radio.driver.context, 3);
    radio.driver.set_filter(radio.driver.context, radio.mac, NULL);
    CHECK(!radio.driver.send(radio.driver.context, ram, 24, false));
    CHECK_EQ(got.count, count);
    CHECK(!memcmp(before, ram, sizeof ram));
    CHECK(s3_radio_stats(&r) == NULL);
    CHECK_EQ(hw.loud, 0);
    CHECK_EQ(hw.transmit, 0);
    CHECK_EQ(hw.awake, 0);
    CHECK_EQ(m.loud_starts, 0);
}

static void starts(void)
{
    fresh();
    unsigned turns;
    CHECK_EQ(bring_up(&turns), 1);
    CHECK(turns > 5 && turns < 100);
    CHECK_EQ(r.facts.slices, turns);
    CHECK_EQ(r.facts.error, S3_RADIO_OK);
    CHECK(r.facts.longest >= S3_RADIO_SLICE_US);
    CHECK(r.facts.longest < S3_RADIO_SLICE_US + 1000);
    CHECK_EQ(m.forbidden, 0);
    CHECK_EQ(hw.loud, 0);
    CHECK_EQ(hw.transmit, 0);
    CHECK_EQ(hw.regs[0xc34 / 4], 0);       /* no interrupt */
    CHECK(radio.ready(radio.driver.context));
    CHECK_EQ(radio.start(radio.driver.context, ram, radio.memory), 1);
    CHECK_EQ(radio.driver.milliseconds(radio.driver.context), hw.now / 80000);
    CHECK(radio.driver.install_key == NULL);
    uint8_t dice[4];
    CHECK(!radio.driver.random(radio.driver.context, dice, 4)); /* no source given */

    /* It hears, and it does not speak. */
    CHECK(air(1, 7, 100));
    CHECK_EQ(radio.poll(radio.driver.context, 8), 1);
    CHECK_EQ(got.count, 1);
    CHECK_EQ(got.channel, 1);
    CHECK_EQ(got.size, 100);
    CHECK_EQ(got.tag, 7);
    CHECK(!radio.driver.send(radio.driver.context, ram, 24, false));
    CHECK(!radio.driver.send(radio.driver.context, ram, 24, true));
    CHECK_EQ(hw.transmit, 0);
    for (unsigned i = radio.memory; i < sizeof ram; i++)
        CHECK_EQ(ram[i], FILL);

    /* A frame in the ring and more on the air while it stops. */
    CHECK(air(1, 8, 200));
    radio.stop(radio.driver.context);
    CHECK_EQ(got.count, 1);
    check_off();
    CHECK_EQ(m.analog[0x6A][0], 0x77);     /* the PHY is off as well */
    radio.stop(radio.driver.context);
    check_off();

    /* And once more from what that left behind. */
    CHECK_EQ(bring_up(&turns), 1);
    CHECK(air(1, 9, 100));
    CHECK_EQ(radio.poll(radio.driver.context, 8), 1);
    CHECK_EQ(got.tag, 9);
    radio.stop(radio.driver.context);
    check_off();
}

/* With a temperature sensor that never answers, its poll loop is cut too. */
static void slow_start(void)
{
    fresh();
    m.tsens_never = true;
    unsigned turns;
    CHECK_EQ(bring_up(&turns), 1);
    CHECK(turns > 20);
    CHECK(r.facts.longest < S3_RADIO_SLICE_US + 1000);
    radio.stop(radio.driver.context);
    check_off();
}

/* The slices end in other places when the chip is faster or slower. */
static void cut_anywhere(void)
{
    unsigned turns;
    for (unsigned access = 60; access < 400; access += 7) {
        fresh();
        hw.access = access;
        CHECK_EQ(bring_up(&turns), 1);
        radio.stop(radio.driver.context);
        check_off();
    }
    for (unsigned polls = 65; polls < 100; polls += 5) {
        fresh();
        hw.bus_polls = polls;
        CHECK_EQ(bring_up(&turns), 1);
        CHECK(turns > 12); /* twice those of a quick bus */
        radio.stop(radio.driver.context);
        check_off();
    }
}

/* Stop after every number of slices, and start again. */
static void stop_in_the_middle(void)
{
    fresh();
    unsigned whole, turns;
    CHECK_EQ(bring_up(&whole), 1);
    radio.stop(radio.driver.context);
    for (unsigned after = 1; after < whole; after++) {
        fresh();
        for (unsigned i = 0; i < after; i++) {
            CHECK_EQ(radio.start(radio.driver.context, ram, radio.memory), 0);
            CHECK(!radio.ready(radio.driver.context));
            CHECK_EQ(radio.poll(radio.driver.context, 8), 0);
            others();
        }
        uint32_t from = hw.now;
        radio.stop(radio.driver.context);
        CHECK(hw.now - from < MHZ * 2000); /* at once */
        check_off();
        CHECK_EQ(got.count, 0);
        if (after % 4 == 1) {
            CHECK_EQ(bring_up(&turns), 1);
            CHECK(air(1, 5, 60));
            CHECK_EQ(radio.poll(radio.driver.context, 8), 1);
            radio.stop(radio.driver.context);
            check_off();
        }
    }
    /* Before the first start. */
    fresh();
    radio.stop(radio.driver.context);
    CHECK_EQ(hw.now, 0);
}

static void fails(s3_radio_error_t error)
{
    unsigned turns;
    CHECK_EQ(bring_up(&turns), -1);
    CHECK_EQ(r.facts.error, error);
    check_off();
    /* The cause is gone: the next start works. */
    m.pll_never = m.busy_never = m.no_window = m.est_never = m.bbpll_never = m.line_never = false;
    m.tx_line = 0;
    hw.stuck_later = hw.stuck_filter = hw.stuck_rx = hw.never_ready = false;
    CHECK_EQ(bring_up(&turns), 1);
    CHECK(air(1, 5, 60));
    radio.stop(radio.driver.context);
    check_off();
}

static void start_failures(void)
{
    fresh();
    m.pll_never = true;
    fails(S3_RADIO_PHY);
    CHECK_EQ(r.facts.phy, PHY_OK);
    fresh();
    m.no_window = true;
    fails(S3_RADIO_PHY);
    fresh();
    m.bbpll_never = true;
    fails(S3_RADIO_PHY);
    fresh();
    m.est_never = true;
    fails(S3_RADIO_PHY);
    fresh();
    m.tx_line = 1;
    fails(S3_RADIO_PHY);
    fresh();
    hw.never_ready = true;
    fails(S3_RADIO_MAC);
    fresh();
    hw.stuck_filter = true;
    fails(S3_RADIO_PHY);
    /* It closes for the calibration and not after the MAC's own reset. */
    fresh();
    CHECK_EQ(radio.start(radio.driver.context, ram, radio.memory), 0);
    hw.stuck_later = true;
    fails(S3_RADIO_PHY);
    fresh();
    hw.stuck_rx = true;
    fails(S3_RADIO_NOT_QUIET);

    /* These touch nothing. */
    fresh();
    CHECK_EQ(radio.start(radio.driver.context, NULL, radio.memory), -1);
    CHECK_EQ(radio.start(radio.driver.context, ram + 8, radio.memory), -1);
    CHECK_EQ(radio.start(radio.driver.context, ram, radio.memory - 1), -1);
    CHECK_EQ(r.facts.error, S3_RADIO_BAD_MEMORY);
    *slot(0x600C0060u) = 0;                /* the CPU runs from the crystal */
    CHECK_EQ(radio.start(radio.driver.context, ram, radio.memory), -1);
    CHECK_EQ(r.facts.error, S3_RADIO_BAD_CLOCK);
    CHECK_EQ(m.writes, 0);
    for (unsigned i = 0; i < sizeof ram; i++)
        CHECK_EQ(ram[i], FILL);
}

static void overflow(void)
{
    fresh();
    unsigned turns, taken = 0, n;
    CHECK_EQ(bring_up(&turns), 1);
    for (unsigned i = 0; i < S3_WIFI_BUFFERS; i++)
        CHECK(air(1, (uint8_t)i, 100 + i));
    for (unsigned i = 0; i < 5; i++)
        CHECK(!air(1, 99, 100));           /* no buffer: lost, and no harm */
    CHECK_EQ(hw.dropped, 5);
    while ((n = radio.poll(radio.driver.context, 3)))
        taken += n;
    CHECK_EQ(taken, S3_WIFI_BUFFERS);
    CHECK_EQ(got.count, S3_WIFI_BUFFERS);
    CHECK_EQ(got.tag, S3_WIFI_BUFFERS - 1);
    /* Reception goes on, for more than a lap. */
    for (unsigned i = 0; i < 3 * S3_WIFI_BUFFERS; i++) {
        CHECK(air(1, (uint8_t)i, 1500));
        CHECK_EQ(radio.poll(radio.driver.context, 8), 1);
        CHECK_EQ(got.tag, i);
        CHECK_EQ(got.size, 1500);
    }
    CHECK_EQ(s3_radio_stats(&r)->canary, 0);
    radio.stop(radio.driver.context);
    check_off();
}

static void retune(void)
{
    fresh();
    unsigned turns;
    void *c = radio.driver.context;
    CHECK_EQ(bring_up(&turns), 1);
    /* Three frames wait, and keep their channel. */
    for (unsigned i = 0; i < 3; i++)
        CHECK(air(1, 1, 100));
    radio.driver.set_channel(c, 6);
    CHECK_EQ(got.count, 0);                /* never from inside the call */
    CHECK_EQ(hw.regs[0xca0 / 4] & 0x1000, 0);
    CHECK(!air(1, 1, 100));
    CHECK(air(6, 6, 100));
    CHECK_EQ(radio.poll(c, 2), 2);
    CHECK_EQ(got.on[1], 2);
    /* Again while one of the first channel is left: only 0 is true. */
    radio.driver.set_channel(c, 11);
    CHECK(air(11, 11, 100));
    CHECK_EQ(radio.poll(c, 8), 3);
    CHECK_EQ(got.on[1], 2);
    CHECK_EQ(got.on[0], 2);
    CHECK_EQ(got.on[11], 1);
    CHECK_EQ(got.on[6], 0);
    /* Twice with nothing new between: still channel 11. */
    CHECK(air(11, 11, 100));
    radio.driver.set_channel(c, 12);
    radio.driver.set_channel(c, 13);
    CHECK(air(13, 13, 100));
    CHECK_EQ(radio.poll(c, 8), 2);
    CHECK_EQ(got.on[11], 2);
    CHECK_EQ(got.on[13], 1);
    CHECK_EQ(got.on[0], 2);
    CHECK(r.facts.tune > 0);

    /* A retune that fails leaves the channel silent, the next one works. */
    m.no_window = true;
    radio.driver.set_channel(c, 3);
    CHECK_EQ(r.facts.failed_tunes, 1);
    m.no_window = false;
    radio.driver.set_channel(c, 4);
    CHECK_EQ(r.facts.failed_tunes, 1);
    CHECK(air(4, 4, 100));
    CHECK_EQ(radio.poll(c, 8), 1);
    CHECK_EQ(got.channel, 4);
    CHECK_EQ(hw.loud, 0);
    radio.stop(c);
    check_off();
}

#if S3_WIFI_TX
static void sends(void)
{
    unsigned turns;
    void *c = radio.driver.context;
    uint8_t frame[60] = {0xb0, 0, 0, 0, 2, 1, 1, 1, 1, 1, 2, 0, 0, 0, 0, 9, 2, 1, 1, 1, 1, 1};
    for (unsigned i = 0; i < 2; i++) {
        run = &RUN;
        fresh();
        CHECK_EQ(bring_up(&turns), 1);
        radio.driver.set_filter(c, radio.mac, frame + 4);
        radio.driver.set_channel(c, 6);
        CHECK(radio.ready(c));
        CHECK_EQ(hw.launched, 0);
        CHECK(radio.driver.send(c, frame, sizeof frame, false));
        CHECK_EQ(hw.launched, 1);
        CHECK_EQ(hw.launched_size, sizeof frame + 4);
        CHECK(!memcmp(hw.launched_from, radio.mac, 6));
        CHECK(radio.ready(c));
        CHECK(radio.driver.send(c, frame, sizeof frame, false));
        CHECK(!radio.ready(c));            /* both buffers are taken */
        CHECK(!radio.driver.send(c, frame, sizeof frame, false));
        if (i)
            break;
        hw.regs[0xcb0 / 4] = 1;            /* done, acknowledged */
        CHECK(radio.ready(c));             /* without a poll */
        CHECK_EQ(hw.launched, 2);
        hw.regs[0xcb0 / 4] = 1;
        CHECK(radio.ready(c));
        CHECK(open());                     /* it acknowledges now */
        radio.stop(c);
        CHECK(!open());
        CHECK(hw.held && !baseband());
    }
    /* A frame that never gets out does not hold up the stop for long. */
    uint32_t from = hw.now;
    radio.stop(c);
    CHECK(hw.now - from < MHZ * 60000);
    CHECK(!(hw.regs[0xd08 / 4] >> 30));
    CHECK(!open());
    CHECK(hw.held && !baseband());

    /* The PHY does not vouch for its power: nothing leaves. */
    power = WIFI_TX_NO_POWER;
    fresh();
    CHECK_EQ(bring_up(&turns), 1);
    radio.driver.set_filter(c, radio.mac, frame + 4);
    CHECK(!radio.driver.send(c, frame, sizeof frame, false));
    CHECK_EQ(hw.launched, 0);
    CHECK(!open());
    radio.stop(c);
    power = 8;
    run = NULL;
}
#endif

/* A first attempt that fails makes the PHY begin again after 5 ms without
 * power. No slice is longer for that. Once it fails early, once late. */
static void second_attempt(void)
{
    for (unsigned late = 0; late < 2; late++) {
        fresh();
        m.bad_searches = late ? 0 : 3;
        m.store_dead = late;
        unsigned turns;
        int up;
        for (turns = 0; !(up = radio.start(radio.driver.context, ram, radio.memory)); turns++) {
            CHECK(turns < 1000);
            m.store_dead &= !(peek(0x60008090u) >> 17 & 1);    /* power off heals it */
        }
        CHECK_EQ(up, 1);
        CHECK_EQ(((const phy_t *)ram)->restarts, 1);
        CHECK_EQ(r.facts.restarts, 1);
        CHECK_EQ(r.facts.pll_retries, late ? 0 : 2);
        CHECK(turns > 10);
        CHECK(r.facts.longest < S3_RADIO_SLICE_US + 1000);
        CHECK(air(1, 7, 100));
        CHECK_EQ(radio.poll(radio.driver.context, 8), 1);
        radio.stop(radio.driver.context);
        check_off();
    }
}

/* What a weak start leaves for a status page. */
static void counters(void)
{
    /* Repeated searches: some, a restart, and one too many for the start. */
    static const struct { unsigned bad, retries, restarts; int up; } SEARCHES[] = {
        {0, 0, 0, 1}, {1, 1, 0, 1}, {2, 2, 0, 1}, {4, 3, 1, 1}, {6, 4, 1, -1}, {0, 0, 0, 1},
    };
    unsigned turns;
    fresh();
    for (unsigned i = 0; i < sizeof SEARCHES / sizeof *SEARCHES; i++) {
        m.bad_searches = SEARCHES[i].bad;
        CHECK_EQ(bring_up(&turns), SEARCHES[i].up);
        CHECK_EQ(r.facts.pll_retries, SEARCHES[i].retries);
        CHECK_EQ(r.facts.restarts, SEARCHES[i].restarts);
        /* Of the start only, and they outlive the lent memory. */
        if (SEARCHES[i].up > 0) {
            m.bad_searches = 1;
            radio.driver.set_channel(radio.driver.context, 6);
        }
        radio.stop(radio.driver.context);
        memset(ram, FILL, sizeof ram);
        CHECK_EQ(r.facts.pll_retries, SEARCHES[i].retries);
        CHECK_EQ(r.facts.restarts, SEARCHES[i].restarts);
        m.bad_searches = 0;
    }
    /* A hop start that is repeated, before and after the one restart. */
    for (unsigned bad = 0; bad < 4; bad++) {
        m.bad_hops = bad;
        CHECK_EQ(bring_up(&turns), 1);
        CHECK_EQ(r.facts.hop_repeats, (bad + 1) / 2);
        CHECK_EQ(r.facts.restarts, bad >= 2);
        radio.stop(radio.driver.context);
        m.bad_hops = 0;
    }
    /* A start that is stopped, or refused, does not keep the numbers before it. */
    m.bad_searches = 2;
    CHECK_EQ(bring_up(&turns), 1);
    radio.stop(radio.driver.context);
    CHECK_EQ(radio.start(radio.driver.context, ram, radio.memory), 0);
    radio.stop(radio.driver.context);
    CHECK_EQ(r.facts.pll_retries, 0);
    m.bad_searches = 2;
    CHECK_EQ(bring_up(&turns), 1);
    radio.stop(radio.driver.context);
    CHECK_EQ(r.facts.pll_retries, 2);
    CHECK_EQ(radio.start(radio.driver.context, NULL, 0), -1);
    CHECK_EQ(r.facts.pll_retries, 0);
}

/* Something writes over the stack between two slices. Last, because the
 * host's thread behind that fiber stays. */
static void broken_stack(void)
{
    fresh();
    CHECK_EQ(radio.start(radio.driver.context, ram, radio.memory), 0);
    uint8_t *stack = r.lent == NULL ? ram : ram + radio.memory - WIFI_MAC_BUFFERS(S3_WIFI_BUFFERS, WIFI_MAC_BUFFER);
    stack = (uint8_t *)((uintptr_t)stack & ~(uintptr_t)15);
    memset(stack, 0, 16);
    CHECK_EQ(radio.start(radio.driver.context, ram, radio.memory), -1);
    CHECK_EQ(r.facts.error, S3_RADIO_STACK_LOST);
    check_off();
}

#ifndef RADIO_TESTS
#define RADIO_TESTS main
#endif
int RADIO_TESTS(void)
{
    starts();
    slow_start();
    cut_anywhere();
    stop_in_the_middle();
    start_failures();
    second_attempt();
    counters();
    overflow();
    retune();
#if S3_WIFI_TX
    sends();
#endif
    broken_stack();
    TEST_END();
}
