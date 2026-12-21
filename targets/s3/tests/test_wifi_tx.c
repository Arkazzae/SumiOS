/* The transmit driver against the MAC model in wifi_tx_model.h. Every
 * test ends with no broken rule. */
#include "test.h"
#include "wifi_tx_model.h"

static struct {
    unsigned count;
    bool answer;        /* send a frame from inside the receive hook */
    bool answered;
} got;

static unsigned make(uint8_t *f, uint8_t type, const uint8_t *to, unsigned size)
{
    memset(f, 0, size);
    for (unsigned i = 24; i < size; i++)
        f[i] = (uint8_t)(i * 7);
    f[0] = type;
    memcpy(f + 4, to, 6);
    memcpy(f + 10, OWN, 6);
    memcpy(f + 16, BSS, 6);
    return size;
}

static const uint8_t ALL[6] = {255, 255, 255, 255, 255, 255};
enum { PROBE = 0x40, AUTH = 0xb0, DATA = 0x08 };

static bool put(uint8_t type, const uint8_t *to, unsigned size)
{
    uint8_t f[WIFI_FRAME_MAX + 8];
    return driver.send(driver.context, f, make(f, type, to, size), false);
}

static void receive(void *sink, const wifi_mac_rx_t *rx)
{
    CHECK(sink == &got);
    (void)rx;
    got.count++;
    if (got.answer)
        got.answered = put(AUTH, BSS, 30);
}

static void start(const wifi_tx_config_t *config)
{
    wifi_tx_config_t c = config ? *config : model_config();
    memset(&got, 0, sizeof got);
    CHECK(model_start(receive, &got, &c));
    CHECK_EQ(hw.tx_writes, 0);
}

/* A run on channel 6 with our address and a BSSID. */
static void ready(const wifi_tx_config_t *config)
{
    start(config);
    CHECK(model_arm(1000, 50, 100000));
    driver.set_channel(driver.context, 6);
    driver.set_filter(driver.context, OWN, BSS);
}

static void end(void)
{
    wifi_tx_disarm(&tx);
    hw.may_send = false;
    CHECK(wifi_mac_quiet(&mac));
    CHECK_EQ(REG(0xd08) >> 30, 0);
    CHECK_EQ(REG(0xc50) >> 30, 0);
    unsigned commits = hw.commits;
    CHECK(!put(AUTH, BSS, 30));
    run_for(5000);
    CHECK_EQ(hw.commits, commits);
    CHECK_EQ(tx.used, 0);
    CHECK_EQ(hw.broken, 0);
}

static on_air_t *last(void)
{
    return &hw.air[(hw.sent - 1) % 64];
}

static void silent_until_armed(void)
{
    start(NULL);
    driver.set_channel(driver.context, 6);
    driver.set_filter(driver.context, OWN, BSS);
    CHECK(!put(PROBE, ALL, 60));
    CHECK(!put(AUTH, BSS, 30));
    run_for(20000);
    wifi_tx_disarm(&tx);
    CHECK(wifi_mac_quiet(&mac));
    CHECK_EQ(hw.channel, 6);
    CHECK(driver.install_key == NULL);

    /* Each limit is needed and has a ceiling. */
    CHECK(!model_arm(0, 10, 1000));
    CHECK(!model_arm(10, 0, 1000));
    CHECK(!model_arm(10, 10, 0));
    CHECK(!model_arm(WIFI_TX_PER_RUN + 1, 10, 1000));
    CHECK(!model_arm(10, WIFI_TX_PER_SECOND + 1, 1000));
    CHECK(!model_arm(10, 10, WIFI_TX_RUN_MS + 1));
    CHECK_EQ(hw.tx_writes, 0);
    CHECK_EQ(hw.commits, 0);

    wifi_tx_config_t c = model_config();
    c.power = NULL;
    start(&c);
    CHECK(!model_arm(10, 10, 1000));
    CHECK_EQ(hw.tx_writes, 0);

    /* Arguments. */
    wifi_tx_t t;
#define REFUSED(change) do { c = model_config(); change; \
    CHECK(!wifi_tx_start(&t, &mac, &c, arena.tx, arena.tx_buffers, TX_COUNT)); } while (0)
    REFUSED(c.delay_us = NULL);
    REFUSED(c.tries = 0);
    REFUSED(c.tries = WIFI_TX_TRIES + 1);
    REFUSED(c.power_cap = WIFI_TX_POWER_CEILING + 1);
    REFUSED(c.basic = 4);
    REFUSED(c.data = 16);
    c = model_config();
    CHECK(!wifi_tx_start(&t, &mac, &c, arena.tx, arena.tx_buffers, 0));
    CHECK(!wifi_tx_start(&t, &mac, &c, arena.tx, arena.tx_buffers, WIFI_TX_SLOTS_MAX + 1));
    CHECK(!wifi_tx_start(&t, &mac, &c, arena.tx, arena.tx_buffers + 1, TX_COUNT));
    CHECK_EQ(hw.broken, 0);
}

static void group_frame(void)
{
    start(NULL);
    CHECK(model_arm(10, 10, 1000));
    driver.set_channel(driver.context, 3);
    driver.set_filter(driver.context, OWN, NULL);
    CHECK(put(PROBE, ALL, 60));
    settle();
    CHECK_EQ(hw.sent, 1);
    on_air_t *a = last();
    uint8_t f[60];
    make(f, PROBE, ALL, 60);
    CHECK_EQ(a->size, 60);
    CHECK(!memcmp(a->bytes, f, 60));    /* duration 0, no Retry bit */
    CHECK_EQ(a->channel, 3);
    CHECK_EQ(a->rate, WIFI_RATE_1M);
    CHECK_EQ(a->response, 0);
    CHECK(!a->answering);               /* no BSSID, no automatic ACK */
    CHECK_EQ(tx.stats.sent, 1);
    end();
}

static void rates(void)
{
    static const struct { uint8_t rate; uint16_t duration; } expect[] = {
        {WIFI_RATE_1M, 314}, {WIFI_RATE_2M, 314}, {WIFI_RATE_5M5, 314}, {WIFI_RATE_11M, 314},
        {WIFI_RATE_6M, 60}, {WIFI_RATE_9M, 60}, {WIFI_RATE_12M, 48}, {WIFI_RATE_18M, 48},
        {WIFI_RATE_24M, 44}, {WIFI_RATE_36M, 44}, {WIFI_RATE_48M, 44}, {WIFI_RATE_54M, 44},
    };
    for (unsigned i = 0; i < sizeof expect / sizeof expect[0]; i++) {
        wifi_tx_config_t c = model_config();
        c.data = expect[i].rate;
        ready(&c);
        CHECK(put(DATA, BSS, WIFI_FRAME_MAX));
        settle();
        CHECK_EQ(last()->size, WIFI_FRAME_MAX);
        CHECK_EQ(last()->rate, expect[i].rate);
        CHECK_EQ(last()->response, 1);
        CHECK(last()->answering);
        CHECK_EQ(last()->bytes[2] | last()->bytes[3] << 8, expect[i].duration);
        /* Management and group frames stay at the basic rate. */
        CHECK(put(AUTH, BSS, 30));
        settle();
        CHECK_EQ(last()->rate, WIFI_RATE_1M);
        CHECK(put(DATA, ALL, 60));
        settle();
        CHECK_EQ(last()->rate, WIFI_RATE_1M);
        CHECK_EQ(tx.stats.sent, 3);
        end();
    }
}

static void refusals(void)
{
    ready(NULL);
    uint8_t f[WIFI_FRAME_MAX + 8];
    unsigned size = make(f, AUTH, BSS, 30);
    CHECK(!driver.send(driver.context, f, size, true));     /* no hardware key */
    CHECK(!driver.send(driver.context, f, 23, false));
    CHECK(!driver.send(driver.context, f, WIFI_FRAME_MAX + 1, false));
    f[10] ^= 4;
    CHECK(!driver.send(driver.context, f, size, false));    /* not our address */
    f[10] ^= 4;
    f[0] = 0xd4;
    CHECK(!driver.send(driver.context, f, size, false));    /* control frame */
    f[0] = AUTH | 1;
    CHECK(!driver.send(driver.context, f, size, false));    /* version */

    hw.power = tx.config.power_cap + 1;
    CHECK(!put(AUTH, BSS, 30));
    hw.power = WIFI_TX_NO_POWER;
    CHECK(!put(AUTH, BSS, 30));
    CHECK_EQ(hw.commits, 0);
    hw.power = tx.config.power_cap;
    CHECK(put(AUTH, BSS, 30));
    /* The power is checked again before a repeat. */
    settle();
    CHECK_EQ(hw.commits, 1);
    SCRIPT(AIR_LOST);
    CHECK(put(AUTH, BSS, 30));
    hw.power = WIFI_TX_NO_POWER;
    settle();
    CHECK_EQ(hw.commits, 2);
    CHECK_EQ(tx.stats.refused, 1);
    /* Automatic ACK goes with the power, and comes back with it. */
    CHECK(wifi_mac_quiet(&mac));
    hw.power = 0;
    run_for(100);
    CHECK(!wifi_mac_quiet(&mac));
    hw.power = tx.config.power_cap + 1;
    run_for(100);
    CHECK(wifi_mac_quiet(&mac));
    hw.power = 0;

    /* Channels 1 to 13 only. */
    driver.set_channel(driver.context, 0);
    driver.set_channel(driver.context, 14);
    CHECK_EQ(hw.channel, 6);
    SCRIPT(AIR_ACK);
    CHECK(put(AUTH, BSS, 30));
    settle();
    CHECK_EQ(last()->channel, 6);
    CHECK_EQ(hw.asked, 6);

    /* Without a valid address there is nothing to send from. */
    static const uint8_t none[6], group[6] = {1};
    driver.set_filter(driver.context, none, BSS);
    CHECK(wifi_mac_quiet(&mac));
    CHECK(!put(AUTH, BSS, 30));
    driver.set_filter(driver.context, group, BSS);
    CHECK(wifi_mac_quiet(&mac));
    CHECK(!put(AUTH, BSS, 30));
    end();

    /* A MAC that was never tuned. */
    start(NULL);
    CHECK(model_arm(10, 10, 1000));
    driver.set_filter(driver.context, OWN, BSS);
    CHECK(!put(AUTH, BSS, 30));
    end();
}

static void retries(void)
{
    /* No ACK at all: four attempts, Retry from the second, a growing
     * window and the basic rate at the end. */
    wifi_tx_config_t c = model_config();
    c.data = WIFI_RATE_11M;
    ready(&c);
    hw.no_dice = true;          /* the backoff is then the whole window */
    SCRIPT(AIR_LOST);
    CHECK(put(DATA, BSS, 200));
    settle();
    CHECK_EQ(hw.sent, 4);
    static const uint16_t window[] = {15, 31, 63, 127};
    for (unsigned i = 0; i < 4; i++) {
        CHECK_EQ(hw.air[i].bytes[1], i ? 0x08 : 0);
        CHECK_EQ(hw.air[i].backoff, window[i]);
        CHECK_EQ(hw.air[i].rate, i < 2 ? WIFI_RATE_11M : WIFI_RATE_1M);
        CHECK(!memcmp(hw.air[i].bytes + 4, hw.air[0].bytes + 4, 196));
    }
    CHECK_EQ(tx.stats.no_ack, 4);
    CHECK_EQ(tx.stats.failed, 1);
    CHECK_EQ(tx.stats.sent, 0);
    /* The next frame starts over with a small window. */
    SCRIPT(AIR_ACK);
    CHECK(put(DATA, BSS, 200));
    settle();
    CHECK_EQ(last()->backoff, 15);
    CHECK_EQ(last()->bytes[1], 0);
    /* A drawn backoff stays inside the window. */
    hw.no_dice = false;
    for (unsigned i = 0; i < 10; i++) {
        CHECK(put(DATA, BSS, 60));
        settle();
        CHECK(last()->backoff <= 15);
    }
    end();

    /* The third attempt gets through. */
    ready(NULL);
    SCRIPT(AIR_LOST, AIR_ACK_LOST, AIR_ACK);
    CHECK(put(AUTH, BSS, 30));
    settle();
    CHECK_EQ(hw.sent, 3);
    CHECK_EQ(tx.stats.sent, 1);
    CHECK_EQ(tx.stats.failed, 0);
    end();

    /* A group frame is never repeated once it has left. */
    ready(NULL);
    SCRIPT(AIR_ERROR);
    hw.code = 1;
    CHECK(put(PROBE, ALL, 60));
    settle();
    CHECK_EQ(hw.commits, 1);
    CHECK_EQ(tx.stats.failed, 1);
    end();
}

static void outcomes(void)
{
    /* A collision: tried again, not marked as a repeat, as it never left. */
    ready(NULL);
    SCRIPT(AIR_COLLISION, AIR_ACK);
    CHECK(put(AUTH, BSS, 30));
    settle();
    CHECK_EQ(hw.commits, 2);
    CHECK_EQ(hw.sent, 1);
    CHECK_EQ(last()->bytes[1], 0);
    CHECK_EQ(tx.stats.collisions, 1);
    CHECK_EQ(tx.stats.sent, 1);
    end();

    /* The medium stays busy: the frame is taken back and tried again. */
    ready(NULL);
    SCRIPT(AIR_BUSY, AIR_ACK);
    CHECK(put(AUTH, BSS, 30));
    settle();
    CHECK_EQ(hw.commits, 2);
    CHECK_EQ(hw.sent, 1);
    CHECK_EQ(last()->bytes[1], 0);
    CHECK_EQ(tx.stats.timeouts, 1);
    CHECK_EQ(tx.stats.sent, 1);
    end();

    /* The hardware says nothing at all: our own deadline. */
    ready(NULL);
    SCRIPT(AIR_SILENT, AIR_ACK);
    CHECK(put(AUTH, BSS, 30));
    run_for(55000);
    CHECK_EQ(hw.commits, 1);
    run_for(10000);
    CHECK_EQ(hw.commits, 2);
    settle();
    CHECK_EQ(tx.stats.timeouts, 1);
    CHECK_EQ(tx.stats.sent, 1);
    end();

    /* It has left, and the report is late: waited for, not sent twice. */
    ready(NULL);
    SCRIPT(AIR_LATE, AIR_ACK);
    CHECK(put(AUTH, BSS, 30));
    settle();
    CHECK_EQ(hw.commits, 1);
    CHECK_EQ(tx.stats.timeouts, 1);
    CHECK_EQ(tx.stats.sent, 1);
    end();

    /* The report never comes: the run closes and none opens again. */
    ready(NULL);
    SCRIPT(AIR_STUCK);
    CHECK(put(AUTH, BSS, 30));
    CHECK(put(AUTH, BSS, 30));
    run_for(130000);
    CHECK_EQ(hw.commits, 1);
    CHECK_EQ(tx.stats.stuck, 1);
    CHECK_EQ(tx.stats.refused, 2);
    CHECK(!tx.armed);
    CHECK(!model_arm(10, 10, 1000));
    end();

    /* Errors: most are tried again, a bad key and unknown results not. */
    static const uint8_t code[] = {0, 1, 3, 4, 5, 0x55};
    for (unsigned i = 0; i < sizeof code; i++) {
        ready(NULL);
        SCRIPT(AIR_ERROR, AIR_ACK);
        hw.code = code[i];
        CHECK(put(AUTH, BSS, 30));
        settle();
        CHECK_EQ(hw.commits, 2);
        CHECK_EQ(last()->bytes[1], 0x08);
        CHECK_EQ(tx.stats.errors, 1);
        CHECK_EQ(tx.stats.sent, 1);
        end();
    }
    ready(NULL);
    SCRIPT(AIR_ERROR, AIR_ODD);
    hw.code = 0xc0;
    CHECK(put(AUTH, BSS, 30));
    CHECK(put(AUTH, BSS, 30));
    settle();
    CHECK_EQ(hw.commits, 2);
    CHECK_EQ(tx.stats.failed, 2);
    end();
}

static void polling(void)
{
    /* Done before the first poll returns, for every buffer at once. */
    ready(NULL);
    SCRIPT(AIR_INSTANT);
    for (unsigned i = 0; i < TX_COUNT; i++)
        CHECK(put(AUTH, BSS, 30 + i));
    for (unsigned i = 0; i < TX_COUNT; i++)
        wifi_tx_poll(&tx, 4);
    CHECK_EQ(hw.sent, TX_COUNT);
    CHECK_EQ(tx.stats.sent, TX_COUNT);
    for (unsigned i = 0; i < TX_COUNT; i++)
        CHECK_EQ(hw.air[i].size, 30 + i);   /* in order */
    end();

    /* A poll far later than the deadline still finds a success. */
    ready(NULL);
    CHECK(put(AUTH, BSS, 30));
    model_delay(NULL, 500000);
    wifi_tx_poll(&tx, 4);
    CHECK_EQ(tx.stats.sent, 1);
    CHECK_EQ(tx.stats.timeouts, 0);
    end();

    /* Every buffer in use, then an answer from the receive hook: send()
     * collects the finished frame and has room for it. */
    ready(NULL);
    for (unsigned i = 0; i < TX_COUNT; i++)
        CHECK(put(AUTH, BSS, 30));
    CHECK(!put(AUTH, BSS, 30));
    CHECK_EQ(tx.stats.busy, 1);
    model_delay(NULL, 5000);
    uint8_t f[64];
    make(f, AUTH, OWN, 30);
    memcpy(f + 10, BSS, 6);
    CHECK(arrive(f, 30, -40));
    CHECK_EQ(hw.acks, 1);
    got.answer = true;
    wifi_tx_poll(&tx, 4);
    CHECK_EQ(got.count, 1);
    CHECK(got.answered);
    settle();
    CHECK_EQ(tx.stats.sent, TX_COUNT + 1);
    end();

    /* Frames that wait behind a silent queue get too old. */
    ready(NULL);
    SCRIPT(AIR_SILENT);
    for (unsigned i = 0; i < TX_COUNT; i++)
        CHECK(put(AUTH, BSS, 30));
    settle();
    CHECK_EQ(tx.stats.failed, 1);
    CHECK_EQ(tx.stats.expired, TX_COUNT - 1);
    CHECK_EQ(hw.commits, 4);
    end();
}

static void limits(void)
{
    /* Attempts per second, counted by the model in any window. */
    start(NULL);
    CHECK(model_arm(1000, 7, 100000));
    driver.set_channel(driver.context, 6);
    driver.set_filter(driver.context, OWN, BSS);
    SCRIPT(AIR_ACK, AIR_LOST);
    uint64_t begin = hw.us;
    while (hw.us - begin < 5000000) {
        put(AUTH, BSS, 30);
        run_for(1000);
    }
    CHECK(hw.sent >= 30 && hw.sent <= 35 && hw.sent < 64);
    for (unsigned i = 7; i < hw.sent; i++)
        CHECK(hw.air[i].at - hw.air[i - 7].at >= 998000);
    /* A new run does not open a new second. */
    unsigned sent = hw.sent;
    for (unsigned i = 0; i < 20; i++) {
        wifi_tx_disarm(&tx);
        CHECK(model_arm(1000, 7, 100000));
        put(AUTH, BSS, 30);
        run_for(10000);
    }
    CHECK(hw.sent - sent <= 7);
    end();

    /* Attempts per run, repeats included. */
    start(NULL);
    CHECK(model_arm(5, 50, 100000));
    driver.set_channel(driver.context, 6);
    driver.set_filter(driver.context, OWN, BSS);
    SCRIPT(AIR_LOST);
    CHECK(put(AUTH, BSS, 30));
    CHECK(put(AUTH, BSS, 30));
    settle();
    CHECK_EQ(hw.sent, 5);
    CHECK(!tx.armed);
    CHECK(wifi_mac_quiet(&mac));
    CHECK_EQ(tx.stats.refused, 1);
    CHECK(!put(AUTH, BSS, 30));
    end();

    /* Time. Automatic ACK ends with the run, also when nothing is sent. */
    start(NULL);
    CHECK(model_arm(5, 50, 300));
    driver.set_channel(driver.context, 6);
    driver.set_filter(driver.context, OWN, BSS);
    CHECK(!wifi_mac_quiet(&mac));
    run_for(299000);
    CHECK(!wifi_mac_quiet(&mac));
    run_for(2000);
    CHECK(wifi_mac_quiet(&mac));
    CHECK(!tx.armed);
    CHECK(!put(AUTH, BSS, 30));
    end();
}

static void changes(void)
{
    /* The station changes the channel and the filter right after a
     * frame. The frame leaves as it was meant. */
    ready(NULL);
    CHECK(put(AUTH, BSS, 30));
    CHECK(put(AUTH, BSS, 31));
    driver.set_channel(driver.context, 11);
    driver.set_filter(driver.context, OWN, NULL);
    CHECK(put(PROBE, ALL, 60));
    CHECK_EQ(hw.channel, 6);
    CHECK(!wifi_mac_quiet(&mac));
    settle();
    CHECK_EQ(hw.sent, 3);
    CHECK_EQ(hw.air[0].channel, 6);
    CHECK_EQ(hw.air[1].channel, 6);
    CHECK(hw.air[1].answering);
    CHECK_EQ(hw.air[2].channel, 11);
    CHECK(!hw.air[2].answering);
    CHECK_EQ(hw.channel, 11);
    CHECK(wifi_mac_quiet(&mac));

    /* Another address: the old one stops answering at once. */
    driver.set_filter(driver.context, OWN, BSS);
    CHECK(!wifi_mac_quiet(&mac));
    CHECK_EQ(REG(0x040), 0xccbbaa02u);
    CHECK_EQ(REG(0x044), 0xeedd);
    uint8_t other[6];
    memcpy(other, OWN, 6);
    other[5]++;
    driver.set_filter(driver.context, other, BSS);
    CHECK_EQ(REG(0x044), 0xefdd);
    driver.set_filter(driver.context, NULL, NULL);
    CHECK(wifi_mac_quiet(&mac));
    end();
}

static void disarm(void)
{
    static const outcome_t during[] = {AIR_ACK, AIR_SILENT, AIR_LATE, AIR_STUCK, AIR_COLLISION,
                                       AIR_INSTANT};
    static const unsigned after[] = {0, 100, 700, 2000, 31000};
    for (unsigned o = 0; o < sizeof during / sizeof during[0]; o++) {
        for (unsigned w = 0; w < sizeof after / sizeof after[0]; w++) {
            ready(NULL);
            script(1, &during[o]);
            CHECK(put(AUTH, BSS, 30));
            CHECK(put(AUTH, BSS, 30));
            model_delay(NULL, after[w]);
            uint64_t begin = hw.us;
            wifi_tx_disarm(&tx);
            CHECK(hw.us - begin <= 21000);
            CHECK_EQ(hw.commits, 1);
            end();
            /* A new run works, unless the hardware kept the frame. */
            bool kept = tx.stats.stuck;
            CHECK(!kept || during[o] == AIR_STUCK || during[o] == AIR_LATE);
            uint32_t sent = tx.stats.sent;
            CHECK(sent <= 1);
            SCRIPT(AIR_ACK);
            CHECK_EQ(model_arm(10, 10, 1000), !kept);
            if (!kept) {
                CHECK(put(AUTH, BSS, 30));
                settle();
                CHECK_EQ(tx.stats.sent, sent + 1);
                end();
            }
        }
    }
}

/* Random frames, outcomes, pauses and changes. Every accepted frame is
 * counted once, and the order on the air is the order of send(). */
static void random_run(void)
{
    uint32_t seed = 1;
    for (unsigned run = 0; run < 300; run++) {
        ready(NULL);
        unsigned accepted = 0, seen = 0;
        int newest = -1;
        for (unsigned n = 0; n < 60 && tx.armed; n++) {
            seed = seed * 1103515245u + 12345u;
            outcome_t o = (outcome_t)((seed >> 8 & 0xff) % (AIR_ODD + 1));
            if (o == AIR_STUCK && (seed >> 27))
                o = AIR_ACK;
            hw.script[0] = o;
            hw.script_size = 1;
            hw.code = seed >> 16 & 0xff;
            uint8_t f[WIFI_FRAME_MAX];
            unsigned size = make(f, seed & 1u << 20 ? DATA : AUTH, seed & 1u << 21 ? ALL : BSS,
                                 26 + (seed >> 10 & 1023));
            f[24] = (uint8_t)accepted;
            accepted += driver.send(driver.context, f, size, false);
            if ((seed >> 5 & 7) == 0)
                driver.set_channel(driver.context, 1 + (seed >> 12) % 13);
            if ((seed >> 5 & 7) == 1)
                driver.set_filter(driver.context, OWN, seed & 1u << 22 ? BSS : NULL);
            model_delay(NULL, seed >> 9 & 0x3fff);
            wifi_tx_poll(&tx, 4);
            for (; seen < hw.sent; seen++) {
                int tag = hw.air[seen % 64].bytes[24];
                CHECK(tag >= newest);
                newest = tag;
            }
        }
        settle();
        wifi_tx_stats_t *s = &tx.stats;
        CHECK_EQ(accepted, s->sent + s->failed + s->expired + s->refused);
        CHECK_EQ(s->attempts, hw.commits);
        CHECK_EQ(s->stray, 0);
        end();
    }
}

int main(void)
{
    silent_until_armed();
    group_frame();
    rates();
    refusals();
    retries();
    outcomes();
    polling();
    limits();
    changes();
    disarm();
    random_run();
    TEST_END();
}
