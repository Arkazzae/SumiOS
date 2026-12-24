/* The battery's converter and the random source beside a closed radio driver
 * on CPU1 (vendor/across.h): battery.c and vault_random.c as they are with the
 * driver in the system, on the registers of adc_model.h. First CPU1 is played
 * by hand, then by a thread that turns its radio on and off all the time. */
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../vendor/kernel.h"
#include "../vendor/port_s3.h"
#include "test.h"
#define S3_VENDOR_ON 1
#define S3_CLOCK_SWITCH
#define S3_ADC_TEST
#define S3_RANDOM_MODEL
unsigned s3_ticks_us;
#include "adc_model.h"

static uint32_t clocks, oscillator, digital[32], word_now, call, resets;
static unsigned reads, elapsed, touched, wrong;
static bool repeat, tainted;
static __thread bool is_cpu1;
static void (*meanwhile)(void);     /* what CPU1 does while CPU0 waits */

static uint32_t *guarded(uint32_t address);
#define REG(address) (*guarded(address))
#define BARRIER() atomic_thread_fence(memory_order_seq_cst)
#include "../vendor/across.c"

static bool mine(void) { return get(&x.bus) == (is_cpu1 ? CPU1 : CPU0); }

/* Who may touch what. The converters' own registers belong to who has the bus,
 * and to nobody on CPU0 while a radio is on. */
static uint32_t *guarded(uint32_t address)
{
    switch (address) {
    case VP_STILL: return &call;
    case MODEM_RESET: return &resets;
    case 0x60008074: return &oscillator;
    case 0x60026014:
        wrong += !mine();
        return &clocks;
    case 0x6003507c:
        /* A word without a source is no use, nor is what comes with it: the
         * next one is the first of another piece. */
        wrong += tainted && elapsed < 500;
        tainted = (get(&x.radio) & VX_RADIO) == VX_RADIO_TURNS ||
                  ((get(&x.radio) & VX_RADIO) == VX_RADIO_OFF && !(mine() && digital[1] & 1u << 24 && clocks & 1u << 15));
        ++reads;
        elapsed = 0;
        word_now += !repeat;
        return &word_now;
    case POWER:
    case 0x60008834:
        wrong += !mine();
        break;
    }
    if (!is_cpu1)
        ++touched;
    if (address >= 0x60040000 && address < 0x60040080) {
        wrong += !mine() || (get(&x.radio) & VX_RADIO) != VX_RADIO_OFF;
        return digital + (address - 0x60040000) / 4;
    }
    return adc_reg(address);
}

static uint32_t bus_read(void *context, uint32_t address)
{
    wrong += !mine();
    return adc_bus_read(context, address);
}

static void bus_write(void *context, uint32_t address, uint32_t v)
{
    wrong += !mine();
    adc_bus_write(context, address, v);
}

static const phy_io_t guarded_io = {bus_read, bus_write, NULL};
#undef ADC_REG
#undef ADC_IO
#undef RNG_IO
#define ADC_REG(address) (*guarded(address))
#define ADC_IO (&guarded_io)
#define RNG_IO (&guarded_io)
#define RNG_REG(address) (*guarded(address))

static bool real;                   /* the other CPU is a thread */
static unsigned waited;

static void settle(unsigned us)
{
    elapsed += us;
    waited += us;
    if (real && us >= 500)
        sched_yield();
    else if (meanwhile)
        meanwhile();
}

#include "../battery.c"
#include "../vault_random.c"

vp_fault_t vp_fault;
void vp_stop(void) { abort(); }

/* CPU0 waits 1 us between two looks. */
static uint32_t now;
uint32_t vk_port_cycles(void)
{
    if (is_cpu1)
        return 0;
    if (real)
        sched_yield();
    else if (meanwhile)
        meanwhile();
    return now += 240;
}
void vk_enter(void) {}
void vk_leave(void) {}

static void begin_again(void)
{
    memset(&chip, 0, sizeof chip);
    memset(&x, 0, sizeof x);
    memset(&vx_facts, 0, sizeof vx_facts);
    chip.version = 1;
    chip.reference = 100u << 1;
    chip.raw = 2350;
    chip.reset = ~0u;
    chip.mask = 1u << 18;
    chip.analogue[7] = 0x65;
    chip.sar[13] = 1u << 31;
    clocks = 0x100;
    oscillator = 7;
    for (unsigned i = 0; i < 32; ++i)
        digital[i] = i * 31 & ~(1u << 24);
    s3_ticks_us = 240;
    reads = elapsed = touched = waited = 0;
    repeat = false;
    meanwhile = NULL;
    active = NULL;
}

static int burst(s3_battery_t *b, int shown)
{
    int result = S3_ADC_PENDING;
    for (int i = 0; i < 40 && result == S3_ADC_PENDING; ++i)
        result = s3_battery_step(b, shown);
    return result;
}

static const uint32_t power = 3u << 29, gate = 3u << 30;

static void battery(void)
{
    begin_again();
    s3_battery_t b = {0};
    CHECK_EQ(burst(&b, -1), 65);
    CHECK_EQ(chip.sar[15] & power, 0);
    CHECK_EQ(x.bus, NOBODY);
    CHECK(chip.sar[65] >> 30 == 3 && chip.clocks & 1u << 28 && !(chip.reset & 1u << 28));

    /* CPU1 has the bus: what is shown stays, and with nothing to show the
     * caller comes again in a millisecond. */
    int millivolts = b.millivolts;
    x.bus = CPU1;
    CHECK_EQ(s3_battery_step(&b, 42), 42);
    CHECK_EQ(b.pending, 0);
    CHECK_EQ(b.millivolts, millivolts);
    CHECK_EQ(s3_battery_step(&b, -1), S3_ADC_PENDING);
    CHECK_EQ(s3_battery_delay(&b), 1);
    CHECK_EQ(b.pending, 0);
    CHECK_EQ(vx_facts.missed, 2);
    CHECK(now < 2 * 60 * 240 + 100000);
    x.bus = NOBODY;
    CHECK_EQ(burst(&b, -1), 65);

    /* The PHY starts to use the converters during a burst, and goes on. */
    CHECK_EQ(s3_battery_step(&b, -1), S3_ADC_PENDING);
    vx_cpu1(true);
    is_cpu1 = true;
    vx_bus_enter();
    vx_converters(VX_PHY, true);
    vx_bus_leave();
    is_cpu1 = false;
    CHECK_EQ(burst(&b, -1), 65);
    CHECK_EQ(chip.sar[15] & power, power);
    CHECK_EQ(chip.sar[65] >> 29, 7);
    CHECK(chip.clocks & 1u << 28);
    CHECK_EQ(burst(&b, -1), 65);
    CHECK_EQ(chip.sar[15] & power, power);
    is_cpu1 = true;
    vx_bus_enter();
    vx_converters(VX_PHY, false);
    vx_bus_leave();
    is_cpu1 = false;
    CHECK_EQ(chip.sar[15] & power, 0);

    /* The end of a burst without the bus: the next one ends it. */
    CHECK_EQ(s3_battery_step(&b, -1), S3_ADC_PENDING);
    x.bus = CPU1;
    s3_battery_yield();
    CHECK_EQ(b.pending, 0);
    CHECK_EQ(chip.sar[3], DISCONNECTED);
    CHECK_EQ(chip.sar[15] & power, power);
    x.bus = NOBODY;
    CHECK_EQ(burst(&b, -1), 65);
    CHECK_EQ(chip.sar[15] & power, 0);

    chip.bus_stuck = true;              /* the bus itself does not answer */
    CHECK_EQ(burst(&b, 42), S3_NO_BATTERY);
    CHECK_EQ(x.bus, NOBODY);
    CHECK_EQ(wrong, 0);
}

static unsigned steps, turn_at;
static uint32_t turn_to;

static void turns(void)
{
    if (++steps == turn_at)
        put(&x.radio, turn_to);
}

static void blinks(void)
{
    if (++steps != 9)
        return;
    vx_radio(VX_RADIO_TURNS);
    vx_radio(VX_RADIO_OFF);
    vx_radio(VX_RADIO_TURNS);
    vx_radio(VX_RADIO_ON);
}

/* The radio turns for 60 ms, and again in the second half of the request. */
static void turns_twice(void)
{
    if (get(&x.radio) == VX_RADIO_TURNS && waited >= 60000)
        put(&x.radio, VX_RADIO_ON);
    else if (get(&x.radio) == VX_RADIO_ON && reads == 18 && elapsed)
        put(&x.radio, 4 + VX_RADIO_TURNS);
}

static void leaves_the_bus(void)
{
    if (++steps == 5) {                 /* CPU1 had it to start its radio */
        put(&x.radio, VX_RADIO_TURNS);
        put(&x.bus, NOBODY);
    } else if (steps == 40) {
        put(&x.radio, VX_RADIO_ON);
    }
}

static bool request(void)
{
    uint8_t bytes[66];
    memset(bytes, 0x77, sizeof bytes);
    reads = steps = waited = 0;
    bool ok = vault_random(bytes + 1, 64);
    CHECK(bytes[0] == 0x77 && bytes[65] == 0x77);
    CHECK(!ok || memcmp(bytes + 1, bytes + 33, 32));
    CHECK_EQ(x.bus, NOBODY);
    CHECK_EQ(chip.analogue[7], 0x65);
    CHECK_EQ(digital[1] & 1u << 24, 0);
    return ok;
}

static void random_bytes(void)
{
    begin_again();
    CHECK(vault_random(NULL, 0));
    uint32_t before[32];
    memcpy(before, digital, sizeof before);
    s3_battery_t b = {0};
    CHECK_EQ(s3_battery_step(&b, -1), S3_ADC_PENDING);
    CHECK(request());                   /* a burst makes room for it */
    CHECK_EQ(b.pending, 0);
    CHECK_EQ(reads, 34);
    CHECK(!memcmp(digital, before, sizeof before));
    CHECK_EQ(chip.sar[15] & power, 0);
    CHECK_EQ(clocks, 0x8100);           /* the generator's clock stays */
    CHECK_EQ(oscillator, 7);

    /* With the radio on, nothing is touched. */
    clocks |= 0x78078f;
    put(&x.radio, VX_RADIO_ON);
    touched = 0;
    x.bus = CPU1;                       /* not even waited for */
    uint8_t bytes[64];
    CHECK(vault_random(bytes, sizeof bytes));
    x.bus = NOBODY;
    CHECK_EQ(touched, 0);
    repeat = true;
    CHECK(!request());                  /* a generator that stands still */
    repeat = false;

    /* It goes off, or into its turn, in the middle. */
    meanwhile = turns;
    turn_at = 9;
    turn_to = VX_RADIO_OFF;
    CHECK(request());
    CHECK_EQ(x.radio & VX_RADIO, VX_RADIO_OFF);
    vx_radio(VX_RADIO_ON);
    meanwhile = blinks;
    CHECK(request());
    CHECK(reads > 34);                  /* off for a moment: that piece again */
    meanwhile = turns;
    turn_to = VX_RADIO_ON;
    turn_at = 3;
    put(&x.radio, VX_RADIO_TURNS);
    CHECK(request());
    CHECK_EQ(x.radio & VX_RADIO, VX_RADIO_ON);
    turn_at = 90;                       /* the longest calibration on the board had 35 ms */
    put(&x.radio, VX_RADIO_TURNS);
    CHECK(request());
    CHECK(waited >= 90000);
    turn_at = 0;
    put(&x.radio, VX_RADIO_TURNS);
    CHECK(!request());                  /* it stays there */
    CHECK_EQ(reads, 0);
    CHECK_EQ(waited, 100000);
    turn_at = 1;                        /* before the first word: no second one */
    turn_to = VX_RADIO_TURNS;
    put(&x.radio, VX_RADIO_ON);
    CHECK(!request());
    CHECK_EQ(reads, 1);
    meanwhile = turns_twice;            /* one limit for the whole request */
    put(&x.radio, VX_RADIO_TURNS);
    CHECK(!request());
    CHECK_EQ(reads, 19);
    CHECK(waited > 100000 && waited < 110000);

    /* It starts while CPU0 waits for the bus. */
    put(&x.radio, VX_RADIO_OFF);
    x.bus = CPU1;
    meanwhile = leaves_the_bus;
    CHECK(request());
    CHECK_EQ(reads, 34);                /* none of them while it turned */

    chip.bus_stuck = true;
    meanwhile = NULL;
    put(&x.radio, VX_RADIO_OFF);
    CHECK(!request());
    chip.bus_stuck = false;
    CHECK(request());
    CHECK_EQ(wrong, 0);
}

/* ---- With a thread */

static atomic_bool over;
static atomic_uint rounds;

static void command(void)               /* of the library, on the bus */
{
    vx_bus_enter();
    wrong += !mine();
    uint32_t was = chip.command;
    sched_yield();
    wrong += chip.command != was;
    vx_bus_leave();
}

static void *radio(void *unused)
{
    (void)unused;
    is_cpu1 = true;
    while (!over) {
        vx_radio(VX_RADIO_TURNS);
        vx_bus_enter();
        guarded(0x60026014)[0] |= 0x78078f;
        vx_converters(VX_PHY, true);
        guarded(0x60008834)[0] = ++rounds;
        vx_bus_leave();
        for (unsigned i = 0; i < 20; ++i)
            command();
        vx_radio(VX_RADIO_ON);
        for (unsigned i = 0; i < 60; ++i) {
            command();
            vx_bus_enter();
            wrong += (*guarded(POWER) & power) != power || (chip.sar[65] & gate) != gate;
            wrong += *guarded(0x60008834) != rounds || (*guarded(0x60026014) & 0x78078f) != 0x78078f;
            vx_bus_leave();
        }
        vx_radio(VX_RADIO_TURNS);
        vx_bus_enter();
        vx_converters(VX_PHY, false);
        guarded(0x60026014)[0] &= ~0x78078fu;
        vx_bus_leave();
        vx_radio(VX_RADIO_OFF);
        for (unsigned i = 0; i < 40; ++i)
            sched_yield();
    }
    return NULL;
}

static void beside_a_radio(void)
{
    begin_again();
    vx_cpu1(true);
    real = true;
    pthread_t cpu1;
    if (pthread_create(&cpu1, NULL, radio, NULL))
        abort();
    s3_battery_t b = {0};
    unsigned random = 0, levels = 0, tries = 0;
    for (; tries < 200000 && (random < 300 || levels < 300 || rounds < 100); ++tries) {
        int result = s3_battery_step(&b, -1);
        levels += result == 65;
        CHECK(result == 65 || result == S3_ADC_PENDING);
        if (tries % 41 == 0)
            random += vault_random((uint8_t[32]){0}, 32);
    }
    over = true;
    pthread_join(cpu1, NULL);
    CHECK(random >= 300 && levels >= 300 && rounds >= 100);
    CHECK_EQ(x.bus, NOBODY);
    CHECK_EQ(wrong, 0);
}

int main(void)
{
    alarm(120);
    battery();
    random_bytes();
    beside_a_radio();
    TEST_END();
}
