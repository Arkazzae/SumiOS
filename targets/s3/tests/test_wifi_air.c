/* The transmit driver with the limits of the product, -DWIFI_TX_PRODUCT=1, on
 * the model of test_wifi_tx.c: attempts and time on the air in any second, runs
 * that are renewed, and what is left on when nobody polls any more. */
#include "test.h"
#include "wifi_tx_model.h"

static struct { uint64_t at; unsigned air; } sent[8192];
static unsigned count;

/* Every attempt that left since the last call, also those nobody heard. */
static void collect_air(void)
{
    CHECK(hw.sent - count <= 64);
    for (; count < hw.sent && count < 8192; count++) {
        const on_air_t *a = &hw.air[count % 64];
        sent[count].at = a->at;
        sent[count].air = wifi_tx_airtime(a->rate, a->size + 4);
    }
}

static bool put(unsigned size)
{
    uint8_t f[WIFI_FRAME_MAX] = {0x08, 1};
    memcpy(f + 4, BSS, 6);
    memcpy(f + 10, OWN, 6);
    memcpy(f + 16, BSS, 6);
    return driver.send(driver.context, f, size, false);
}

static void start(uint8_t rate, const wifi_tx_run_t *run)
{
    wifi_tx_config_t c = model_config();
    c.basic = c.data = rate;
    CHECK(model_start(NULL, NULL, &c));
    count = 0;
    CHECK(model_arm(run->frames, run->per_second, run->milliseconds));
    driver.set_channel(driver.context, 6);
    driver.set_filter(driver.context, OWN, BSS);
}

static void end(void)
{
    wifi_tx_disarm(&tx);
    CHECK(wifi_mac_quiet(&mac));
    CHECK_EQ(hw.broken, 0);
}

static const wifi_tx_run_t RUN = {WIFI_TX_PER_RUN, WIFI_TX_PER_SECOND, WIFI_TX_RUN_MS};

/* IEEE 802.11-2020 15.3, 16.3 and 17.4, worked out by hand. */
static void airtime_of_a_frame(void)
{
    static const struct { unsigned rate, length, us; } AT[] = {
        {WIFI_RATE_1M, 100, 992}, {WIFI_RATE_2M, 100, 592}, {WIFI_RATE_5M5, 100, 338},
        {WIFI_RATE_11M, 100, 265}, {WIFI_RATE_1M, 1558, 12656},
        {WIFI_RATE_6M, 100, 166}, {WIFI_RATE_9M, 100, 118}, {WIFI_RATE_12M, 100, 98},
        {WIFI_RATE_18M, 100, 74}, {WIFI_RATE_24M, 100, 62}, {WIFI_RATE_36M, 100, 50},
        {WIFI_RATE_48M, 100, 46}, {WIFI_RATE_54M, 100, 42}, {WIFI_RATE_6M, 1558, 2110},
    };
    for (unsigned i = 0; i < sizeof AT / sizeof *AT; i++)
        CHECK_EQ(wifi_tx_airtime(AT[i].rate, AT[i].length), AT[i].us);
}

/* Send as fast as it takes frames, and look at every second. */
static void any_second(uint8_t rate, unsigned size, unsigned per_second, bool lost)
{
    wifi_tx_run_t run = RUN;
    run.per_second = (uint16_t)per_second;
    start(rate, &run);
    if (lost)
        SCRIPT(AIR_ACK, AIR_LOST);
    for (unsigned ms = 0; ms < 6000; ms++) {
        put(size);
        put(size);
        run_for(1000);
        collect_air();
        if (ms % 500 == 499)
            CHECK(wifi_tx_renew(&tx));
    }
    unsigned most = 0, most_air = 0;
    for (unsigned i = 0; i < count; i++) {
        unsigned n = 0, air = 0;
        /* An attempt is counted when it is started, up to 0.4 ms and a backoff before. */
        for (unsigned j = i; j < count && sent[j].at < sent[i].at + 990000; j++) {
            n++;
            air += sent[j].air;
        }
        most = n > most ? n : most;
        most_air = air > most_air ? air : most_air;
    }
    printf("rate %u, %u bytes, %u a second: at most %u attempts and %u us on the air\n",
           rate, size, per_second, most, most_air);
    CHECK(count < 8192);
    CHECK(most <= per_second);
    CHECK(most_air <= WIFI_TX_AIR_US);
    /* And not much less than allowed: one of the two is nearly used up. */
    CHECK(most * 10 >= per_second * 9 || most_air * 10 >= WIFI_TX_AIR_US * 9);
    end();
}

/* The end of a run does not open a new second. */
static void across_runs(void)
{
    start(WIFI_RATE_1M, &RUN);
    for (unsigned i = 0; i < 30; i++) {
        put(1500);
        run_for(20000);
        wifi_tx_disarm(&tx);
        CHECK(model_arm(RUN.frames, RUN.per_second, RUN.milliseconds));
    }
    CHECK(hw.sent <= 16);                  /* 12.2 ms each */
    CHECK(hw.sent >= 15);
    end();
    /* A long pause, longer than all spans, clears them. */
    CHECK(model_arm(RUN.frames, RUN.per_second, RUN.milliseconds));
    unsigned before = hw.sent;
    hw.us += 5000000;
    CHECK(put(1500));
    settle();
    CHECK_EQ(hw.sent, before + 1);
    end();
}

/* Wherever in a span an attempt falls, the next waits a whole second. */
static void one_a_second(void)
{
    for (unsigned late = 0; late < 50; late += 7) {
        start(WIFI_RATE_6M, &(wifi_tx_run_t){10, 1, 10000});
        run_for(1000 * late + 100);
        for (unsigned ms = 0; ms < 1200; ms++) { /* one always waits */
            put(100);
            run_for(1000);
        }
        collect_air();
        CHECK_EQ(count, 2);
        uint64_t gap = sent[1].at - sent[0].at;
        CHECK(gap >= 999000 && gap <= 1053000);
        end();
    }
}

static void renewal(void)
{
    CHECK_EQ(WIFI_TX_PER_SECOND, 400);
    CHECK_EQ(WIFI_TX_AIR_US, 200000);
    CHECK_EQ(WIFI_TX_RUN_MS, 10000);
    CHECK(!wifi_tx_arm(&tx, &(wifi_tx_run_t){WIFI_TX_PER_RUN + 1, 10, 1000}));
    CHECK(!wifi_tx_arm(&tx, &(wifi_tx_run_t){10, WIFI_TX_PER_SECOND + 1, 1000}));
    CHECK(!wifi_tx_arm(&tx, &(wifi_tx_run_t){10, 10, WIFI_TX_RUN_MS + 1}));
    CHECK(!wifi_tx_renew(&tx));            /* none is open */

    /* Time: renewed it goes on, with the acknowledgements. Then nobody does. */
    start(WIFI_RATE_6M, &(wifi_tx_run_t){1000, 100, 300});
    for (unsigned i = 0; i < 20; i++) {
        run_for(200000);
        CHECK(wifi_tx_renew(&tx));
        CHECK(!wifi_mac_quiet(&mac));
    }
    run_for(299000);
    CHECK(!wifi_mac_quiet(&mac));
    run_for(2000);
    CHECK(wifi_mac_quiet(&mac));
    CHECK(!wifi_tx_renew(&tx));
    end();

    /* Attempts, and the frame that waits stays. */
    start(WIFI_RATE_6M, &(wifi_tx_run_t){5, 100, 10000});
    SCRIPT(AIR_LOST, AIR_LOST, AIR_LOST, AIR_ACK);
    CHECK(put(100));
    CHECK(put(100));
    for (unsigned i = 0; i < 100 && tx.used_frames < 3; i++)
        run_for(500);
    CHECK_EQ(tx.used, 2);
    CHECK(wifi_tx_renew(&tx));
    CHECK_EQ(tx.used, 2);
    settle();
    CHECK_EQ(tx.stats.refused, 0);
    CHECK_EQ(tx.stats.attempts, 8);
    end();

    /* Too late: nobody looked for longer than the run. It is not renewed. */
    start(WIFI_RATE_6M, &(wifi_tx_run_t){1000, 100, 300});
    hw.us += 301000;
    CHECK(!wifi_tx_renew(&tx));
    run_for(100);
    CHECK(wifi_mac_quiet(&mac));
    end();

    /* Nor is a driver whose hardware kept a frame. */
    start(WIFI_RATE_6M, &RUN);
    SCRIPT(AIR_STUCK);
    CHECK(put(100));
    run_for(200000);
    CHECK_EQ(tx.stats.stuck, 1);
    CHECK(!wifi_tx_renew(&tx));
    CHECK(!wifi_tx_arm(&tx, &RUN));
}

/* The CPU hangs with a run open. What the hardware goes on doing by itself is
 * one attempt and the acknowledgements. Those end with a reset only. */
static void hang(void)
{
    start(WIFI_RATE_6M, &RUN);
    SCRIPT(AIR_LOST);
    CHECK(put(100));
    CHECK(put(100));
    for (unsigned i = 0; i < 15500; i++) { /* no poll until the guard's reset */
        hw.us += 1000;
        progress();
    }
    CHECK_EQ(hw.sent, 1);
    uint8_t f[60] = {0x08, 2};
    memcpy(f + 4, OWN, 6);
    CHECK(arrive(f, sizeof f, -50));       /* the model acknowledges it */
}

int main(void)
{
    airtime_of_a_frame();
    any_second(WIFI_RATE_1M, 1500, 400, false);
    any_second(WIFI_RATE_1M, 96, 400, true);
    any_second(WIFI_RATE_6M, 96, 400, false);
    any_second(WIFI_RATE_6M, 1500, 400, true);
    any_second(WIFI_RATE_11M, 96, 120, false);
    across_runs();
    one_a_second();
    renewal();
    hang();
    TEST_END();
}
