/* The receive PHY bring-up against a register model: MMIO words in a
 * sparse map, the two analog bus masters with their blocks, a BBPLL done
 * flag, an RF PLL band search with a lock window, the temperature
 * sensor and the baseband reset in FE 0x114 bit 23. For the receive
 * calibration it also has the pbus lines, a receiver whose offset
 * depends on the DC DACs, the IQ estimator and the RC counter. The model
 * counts every poll and every write that could open a transmit path:
 * pbus blocks 4 and 5, the TX clock, the RF loopback, and in manual pbus
 * mode anything outside the few words the calibration needs. */
#include "test.h"
#include "../radio/phy/phy.h"
#include "../radio/phy/analog.h"
#include "../radio/phy/measured.h"
#include "../radio/phy/rxcal.h"
#include <string.h>

enum { WORDS = 4096 };

static struct {
    uint32_t addr[WORDS], value[WORDS];
    unsigned used;
    uint8_t analog[256][64];
    unsigned busy_polls;      /* polls of a command before busy clears */
    bool busy_never, bbpll_never, pll_never, tsens_never, no_window;
    unsigned pll_reads, forbidden, delays;
    int window_low, window_high, search_cap;
    unsigned gain_writes;
    bool hop_low, bus_before_hop_reset;
    unsigned hop_resets;      /* low-high pulses of I2C_ANA+0x130 bit 17 */
    unsigned hop_starts, hop_busy; /* bit 8 pulses; busy reads left */
    bool hop_dead, hop_stuck;  /* module never moves; busy never clears */

    uint16_t line[6][3];       /* pbus values by block and register */
    unsigned lines_set, estimates;
    bool manual, line_never, est_never, est_flat;
    int polarity;              /* sign of the estimator against the DACs */
    unsigned loud_from, loud_count; /* estimates with a signal on the air */
    uint8_t rc_code;
    unsigned rc_starts;
    uint32_t gain[256][2];
    uint32_t tx_line;          /* what block 4 reads back, whatever resets do */
    uint32_t noise;            /* random state; 0 means exact means */
    int drift;                 /* codes DAC 1 is off per channel number */
    unsigned agc_triggers;     /* AGC restarts with the pbus in work mode */
} m;

/* The offsets the model receiver needs: DAC 1 per front-end gain, DAC 2
 * per set of baseband stages. Every line below is made up. */
static int null1(unsigned fe, unsigned axis)
{
    return axis ? 0x11c + (int)(fe >> 5) : 0x0f0 - (int)(fe >> 4);
}

static int null2(unsigned stages, unsigned axis)
{
    static const int I[4] = {0x113, 0x113, 0x10a, 0x105}, Q[4] = {0x0f8, 0x0f8, 0x0fd, 0x102};
    unsigned n = stages == 0 ? 0 : stages == 1 ? 1 : stages == 3 ? 2 : 3;
    return axis ? Q[n] : I[n];
}

static uint32_t *slot(uint32_t a)
{
    for (unsigned i = 0; i < m.used; i++)
        if (m.addr[i] == a)
            return &m.value[i];
    if (m.used == WORDS) {
        static uint32_t spare;
        return &spare;
    }
    m.addr[m.used] = a;
    m.value[m.used] = 0;
    return &m.value[m.used++];
}

static uint32_t peek(uint32_t a)
{
    return *slot(a);
}

static uint8_t analog_get(uint8_t block, uint8_t reg)
{
    if (block == 0x62 && reg == 7) {
        m.pll_reads++;
        return (!m.pll_never && m.pll_reads >= 3) ? 3 : 1;
    }
    if (block == 0x62 && reg == 5)
        return (uint8_t)m.search_cap;
    if (block == 0x62 && reg == 0x0c) {
        int cap = m.analog[0x62][1];
        if (m.no_window)
            return 0;
        return cap <= m.window_low ? 4 : cap >= m.window_high ? 8 : 0;
    }
    return m.analog[block][reg & 63];
}

/* Channel the RF PLL is on, from its divider; 14 is 2484 MHz. */
static unsigned pll_channel(void)
{
    uint32_t n = (uint32_t)m.analog[0x63][3] << 16 | (uint32_t)m.analog[0x63][4] << 8 |
                 m.analog[0x63][5];
    for (unsigned c = 1; c < 14; c++)
        if (phy_divider(2407 + 5 * c) == n)
            return c;
    return n == phy_divider(2484) ? 14 : 0;
}

/* What the channel adds to DAC 1's null: nothing on 2484 MHz. */
static int channel_shift(unsigned channel, unsigned axis)
{
    int d = (14 - (int)channel) * m.drift / 6;
    return axis ? -d : d;
}

/* One estimator run over 4096 samples: sums with six fraction bits, and
 * the power sum. */
static void estimator_run(void)
{
    unsigned fe = m.line[0][1] & 0x7f, stages = 0, gain = 1;
    for (unsigned i = 0; i < 5; i++)
        if (m.line[1][2] >> (5 - i) & 1) {
            stages |= 1u << i;
            gain *= 2;
        }
    unsigned channel = pll_channel();
    CHECK(channel);
    bool loud = m.estimates >= m.loud_from && m.estimates < m.loud_from + m.loud_count;
    int32_t dc[2];
    int64_t power = loud ? 90000 : 200;
    for (unsigned k = 0; k < 2; k++) {
        int first = m.line[2 + k][1] - null1(fe, k) - channel_shift(channel, k);
        int second = m.line[2 + k][2] - null2(stages, k);
        dc[k] = m.est_flat ? 7 : m.polarity * (first * (int)gain + second);
        if (loud)
            dc[k] += 150;
        power += (int64_t)dc[k] * dc[k];
    }
    m.estimates++;
    for (unsigned k = 0; k < 2; k++) {
        int32_t error = 0; /* up to one unit either way */
        if (m.noise) {
            m.noise = m.noise * 1103515245u + 12345u;
            error = (int32_t)(m.noise >> 8 & 0x7ffff) - (1 << 18);
        }
        *slot(k ? 0x60006160u : 0x6000615Cu) = (uint32_t)(dc[k] * (1 << 18) + error);
    }
    *slot(0x60006164u) = (uint32_t)(power << 9);
    if (!m.est_never)
        *slot(0x60006174u) |= 1u << 16;
}

static void pbus_command(uint32_t v)
{
    unsigned block = v >> 2 & 7, reg = v >> 15 & 3, value = v >> 6 & 0x1ff;
    m.lines_set++;
    if (!m.manual || block > 3 || (reg != 1 && reg != 2)) {
        m.forbidden++;
        return;
    }
    m.line[block][reg] = (uint16_t)value;
}

/* Words the calibration may write while it holds the pbus. */
static bool manual_allowed(uint32_t a)
{
    return a == 0x60006104u || a == 0x6000610Cu || a == 0x60006110u || a == 0x60006144u ||
           a == 0x6001C02Cu;
}

static uint32_t reg_read(void *context, uint32_t a)
{
    (void)context;
    uint32_t *p = slot(a);
    if (a == 0x6000E168u && (m.hop_stuck || m.hop_busy)) {
        if (m.hop_busy)
            m.hop_busy--;
        return *p | 1u << 31;
    }
    if (a == ANALOG_HOST0 || a == ANALOG_HOST1) {
        if (m.busy_never)
            return *p | ANALOG_BUSY;
        if (m.busy_polls) {
            m.busy_polls--;
            return *p | ANALOG_BUSY;
        }
        return *p;
    }
    if (a == 0x60006120u)
        return *p | m.tx_line;
    if (a == 0x60006110u && m.line_never)
        return *p | 1u << 31;
    if (a == ANALOG_CONF0)
        return m.bbpll_never ? *p & ~(1u << 24) : *p | 1u << 24;
    if (a == 0x60008850u) {
        if (m.tsens_never || !(*p & (1u << 24)))
            return *p & ~0x1ffu;
        return (*p & ~0x1ffu) | 1u << 8 | 0x57;
    }
    return *p;
}

static void reg_write(void *context, uint32_t a, uint32_t v)
{
    (void)context;
    uint32_t old = *slot(a);
    if (a == 0x6001C02Cu && v & 1u << 23 && !(old & 1u << 23) && !m.manual) {
        CHECK_EQ(v >> 24, 0x32);
        m.agc_triggers++;
    }
    if (m.manual && !manual_allowed(a))
        m.forbidden++;
    if (a == 0x6000E0C4u && v & 1u << 8 && !(*slot(a) & 1u << 8)) {
        m.hop_starts++;
        m.hop_busy = 2;
        if (!m.hop_dead)
            *slot(0x6000E170u) = (*slot(0x6000E170u) & ~0x00fe0000u) | (v & 0xfeu) << 16;
    }
    if (a == 0x6000E130u) {
        if (!(v & 1u << 17))
            m.hop_low = true;
        else if (m.hop_low) {
            m.hop_low = false;
            m.hop_resets++;
        }
    }
    if ((a == ANALOG_HOST0 || a == ANALOG_HOST1) && !m.hop_resets)
        m.bus_before_hop_reset = true;
    if (a == 0x60006104u) {
        m.manual = v & 1;
        if (v & 2 && !(old & 2))
            pbus_command(v);
    }
    if (a == 0x60006110u && v & 3u << 16)
        m.forbidden++;
    if (a == 0x60006144u && v & 2 && !(old & 2)) {
        CHECK_EQ(v & 0x3ffcu, 0x3ffcu); /* 4096 samples */
        if (!(peek(0x60006110u) >> 14 & 3) || !(v & 1) || !(peek(0x6002600Cu) & 2))
            m.forbidden++; /* not clocked, or not enabled */
        estimator_run();
    }
    if (a == 0x60006144u && !(v & 1))
        *slot(0x60006174u) &= ~(1u << 16);
    if (a == ANALOG_HOST0 || a == ANALOG_HOST1) {
        uint8_t block = (uint8_t)v, reg = (uint8_t)(v >> 8);
        if (!(v & ANALOG_COMMAND))
            m.forbidden++;
        CHECK_EQ(analog_host(block), a == ANALOG_HOST1);
        if (v & ANALOG_WRITE) {
            uint8_t data = (uint8_t)(v >> 16);
            if (block == 0x67 && reg == 0 && data & 0x40)
                m.forbidden++; /* RF loopback */
            if (block == 0x6A && reg == 4 && data & 8 && !(m.analog[0x6A][4] & 8) && data & 1 &&
                m.analog[0x61][8] & 4) {
                m.rc_starts++;
                m.analog[0x6A][5] = m.rc_code;
            }
            m.analog[block][reg & 63] = (uint8_t)(v >> 16);
            *slot(a) = v;
        } else {
            *slot(a) = (v & 0xffffu) | (uint32_t)analog_get(block, reg) << 16;
        }
        return;
    }
    if (a == 0x600060C8u && (v & 0x100ffu) == 0x1000fu)
        m.gain_writes++;
    if (a == 0x600060C8u && v & 1u << 16)
        m.gain[v >> 8 & 0xff][v & 0xf0 ? 1 : 0] = peek(0x600060CCu);
    if (a == 0x60006114u && (v & 1u << 23)) {
        /* Self-clearing reset: on the device the AGC and baseband words
         * and FE 0x118-0x120 read back at reset values afterwards. */
        for (unsigned i = 0; i < m.used; i++)
            if ((m.addr[i] >= 0x6001C000u && m.addr[i] < 0x6001D100u) ||
                (m.addr[i] >= 0x60006118u && m.addr[i] <= 0x60006120u))
                m.value[i] = 0;
        v &= ~(1u << 23);
    }
    *slot(a) = v;
}

static void delay(void *context, unsigned us)
{
    (void)context;
    m.delays += us;
}

static const phy_io_t IO = {reg_read, reg_write, delay};

static void reset_model(void)
{
    memset(&m, 0, sizeof m);
    m.window_low = 0xc8;
    m.window_high = 0xd4;
    m.search_cap = 0xd0;
    m.polarity = 1;
    m.rc_code = 40;
    m.line[0][1] = m.line[1][1] = 0;
    *slot(0x6000610Cu) = 1u << 27; /* work mode after reset */
}

static void test_divider(void)
{
    /* Bytes the PHY wrote to the modulator on channels 1, 6 and 11 and
     * at the two band edges it calibrates. */
    CHECK_EQ(phy_divider(2412), 0x306666);
    CHECK_EQ(phy_divider(2437), 0x313bbb);
    CHECK_EQ(phy_divider(2462), 0x321111);
    CHECK_EQ(phy_divider(2400), 0x300000);
    CHECK_EQ(phy_divider(2464), 0x322222);
}

static void test_analog_bus(void)
{
    reset_model();
    analog_t a = {&IO, NULL, false};
    analog_write(&a, 0x67, 0x24, 0x48);
    CHECK_EQ(m.analog[0x67][0x24], 0x48);
    CHECK_EQ(peek(ANALOG_HOST1) & 0xff, 0x67);
    analog_write(&a, 0x6A, 2, 0x58);
    CHECK_EQ(peek(ANALOG_HOST0) & 0xff, 0x6A);
    analog_write_bits(&a, 0x62, 0, 6, 5, 3);
    CHECK_EQ(m.analog[0x62][0], 0x60);
    CHECK_EQ(analog_read(&a, 0x67, 0x24), 0x48);
    CHECK_EQ(peek(ANALOG_GATE), ~analog_gate(0x67));
    CHECK_EQ(peek(ANALOG_ENABLE) & 0x1fe00u, 0x1fe00u);
    CHECK_EQ(analog_gate(0x66), 1u << 17);
    CHECK_EQ(analog_gate(0x69), 1u << 18);
    CHECK(!a.timed_out);
    m.busy_polls = 5;
    analog_write(&a, 0x62, 1, 0xce);
    CHECK(!a.timed_out);
    m.busy_never = true;
    analog_write(&a, 0x62, 1, 0xce);
    CHECK(a.timed_out);
}

static void test_start(void)
{
    reset_model();
    phy_t phy;
    phy_config_t config = {&IO, NULL, NULL};
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_NOT_CALIBRATED);
    CHECK_EQ(m.forbidden, 0);
    CHECK_EQ(phy.channel, 6);
    CHECK_EQ(phy.cap_low[6], 0xc8);
    CHECK_EQ(phy.cap_high[6], 0xd4);
    CHECK_EQ(phy.cap[6], 0xce);
    CHECK_EQ(m.analog[0x62][1], 0xce);
    CHECK_EQ(m.analog[0x62][2] & 0x80, 0x80);
    CHECK_EQ(m.analog[0x62][0x0b], 0x48);
    CHECK_EQ(m.analog[0x63][0], 0x17);
    CHECK_EQ(m.analog[0x62][3], 0x7f);
    CHECK_EQ(m.analog[0x62][8], 0x00);
    CHECK_EQ(m.analog[0x63][3], 0x31);
    CHECK_EQ(m.analog[0x63][4], 0x3b);
    CHECK_EQ(m.analog[0x63][5], 0xbb);
    for (unsigned i = 0; i < PHY_ANALOG_INIT_COUNT; i++) {
        const phy_analog_t *t = &PHY_ANALOG_INIT[i];
        if (t->block == 0x62 || t->block == 0x63)
            continue;
        CHECK_EQ(m.analog[t->block][t->reg], t->value);
    }
    for (unsigned i = 0; i < PHY_DIGITAL_INIT_COUNT; i++) {
        const phy_field_t *f = &PHY_DIGITAL_INIT[i];
        if (f->address == 0x6000E0C4u || f->address == 0x60006114u)
            continue; /* low byte retuned */
        CHECK_EQ(peek(f->address) & f->mask, f->value & f->mask);
    }
    /* Measured per-channel words of channel 6. */
    CHECK_EQ(peek(0x6001CC48u), 0x170433aeu);
    CHECK_EQ(peek(0x6000E0C4u), 0xc142284au);
    CHECK_EQ(peek(0x6000E150u) & 0x1ff40000u, 0x12500000u);
    CHECK_EQ(peek(0x6000E168u) & 0xff00ff00u, 0x2500ff00u);
    CHECK_EQ(peek(0x6000E170u) & 0x00ff0000u, 0x004a0000u); /* module reached it */
    CHECK_EQ(m.hop_starts, 1);
    CHECK_EQ(peek(0x6000E0C4u) >> 8 & 1, 0);
    CHECK_EQ(peek(0x6000E14Cu) >> 24, 0xff);
    CHECK_EQ(peek(0x6001D004u) >> 31, 1);
    CHECK_EQ(peek(0x6002600Cu), 0x10000002u);
    CHECK_EQ(peek(0x60006114u), 0x0001d000u); /* bit 23 is a reset */
    CHECK_EQ(peek(0x6003509Cu), 0); /* hardware frequency setting stays off */
    CHECK_EQ(m.hop_resets, 1);      /* hop module reset once, before the bus */
    CHECK(!m.bus_before_hop_reset);
    CHECK_EQ(peek(0x6000E130u) >> 17 & 1, 1);
    CHECK_EQ(peek(0x60006024u), 0);
    CHECK_EQ(peek(0x60026014u) & 0x00FB9FCFu, 0x00FB9FCFu);
    CHECK_EQ(phy.tsens_raw, 0x57);
    CHECK_EQ(phy.temperature_x10, 176);
    CHECK_EQ(m.gain_writes, 0);

    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK_EQ(peek(0x6001CC48u), 0x17043ed5u);
    CHECK_EQ(peek(0x6000E0C4u), 0xc1422818u);
    CHECK_EQ(peek(0x6000E150u) & 0x1ff40000u, 0x10c00000u);
    CHECK_EQ(peek(0x6000E168u) & 0xff00ff00u, 0x0c001700u);
    CHECK_EQ(peek(0x6000E170u) & 0x00ff0000u, 0x00180000u);
    CHECK_EQ(peek(0x6000E14Cu) >> 24, 0x17);
    CHECK_EQ(m.analog[0x63][3], 0x30);
    CHECK_EQ(phy_tune(&phy, 11), PHY_OK);
    CHECK_EQ(peek(0x6000E0C4u), 0xc142287cu);
    CHECK_EQ(peek(0x6000E150u) & 0x1ff40000u, 0x13e00000u);
    CHECK_EQ(peek(0x6000E168u) & 0xff00ff00u, 0x3e00ff00u);
    CHECK_EQ(peek(0x6000E170u) & 0x00ff0000u, 0x007c0000u);
    CHECK_EQ(m.hop_starts, 3);
    CHECK_EQ(phy_tune(&phy, 3), PHY_OK);
    CHECK_EQ(phy.channel, 3);
    CHECK_EQ(peek(0x6001CC48u), 0x17043a58u);
    CHECK_EQ(peek(0x6000E14Cu) >> 24, 0xff);
    CHECK_EQ(phy_tune(&phy, 13), PHY_OK);
    CHECK_EQ(peek(0x6001CC48u), 0x17042473u);
    CHECK_EQ(peek(0x6000E0C4u) & 0xff, 0x90);
    CHECK_EQ(m.analog[0x63][3], 0x32);
    CHECK_EQ(phy_tune(&phy, 0), PHY_BAD_CHANNEL);
    CHECK_EQ(phy_tune(&phy, 14), PHY_BAD_CHANNEL);
    CHECK_EQ(m.forbidden, 0);

    phy_stop(&phy);
    CHECK_EQ(m.analog[0x6A][0], 0x77);
    CHECK_EQ(m.analog[0x67][2], 0x06);
    CHECK_EQ(peek(0x6002600Cu) & 2, 0);
    CHECK_EQ(peek(0x600061C0u), 0x5555);
    CHECK(!phy.started);
}

/* A made-up ladder: five front-end gains, four sets of stages. */
static const uint16_t LADDER[] = {
    0x0300, 0x0302, 0x0309, 0x1900, 0x190b, 0x191a, 0x3100, 0x313d,
    0x5508, 0x551c, 0x5538, 0x7f08, 0x7f19, 0x7f38, 0x7f3d,
};
enum { STEPS = sizeof LADDER / sizeof LADDER[0], TOPS = 4 /* with front end 0x7f */ };
/* Made-up trim rule: ratios 1/4, 3/8 and 1/2. */
static const phy_rx_cal_t CAL = {
    LADDER, STEPS, 24, 4, {1024, 1024, 1536, 1536, 2048, 1024, 1024, 4095},
};

/* Everything the calibration borrowed is back in its working state. */
static void check_restored(void)
{
    CHECK_EQ(m.forbidden, 0);
    CHECK(!m.manual);
    CHECK_EQ(peek(0x60006104u) & 3, 0);
    CHECK_EQ(peek(0x6000610Cu) >> 27 & 1, 1);
    CHECK_EQ(peek(0x60006110u) & 0x3c000u, 0);
    CHECK_EQ(m.analog[0x61][8] & 4, 0);
    CHECK_EQ(m.analog[0x6A][4] & 1, 0);
    for (unsigned i = 0; i < PHY_DIGITAL_INIT_COUNT; i++) {
        const phy_field_t *f = &PHY_DIGITAL_INIT[i];
        if (f->address == 0x6000E0C4u || f->address == 0x60006114u ||
            f->address == 0x600060C8u)
            continue;
        CHECK_EQ(peek(f->address) & f->mask, f->value & f->mask);
    }
}

/* Offset left at the output of every ladder step, in estimator units,
 * read back from the gain memory. */
static void check_offsets(const phy_t *phy, int slack)
{
    unsigned channel = pll_channel();
    CHECK_EQ(phy->fe_count, 5);
    CHECK_EQ(phy->bb_count, 4);
    for (unsigned i = 0; i < STEPS; i++) {
        uint32_t low = m.gain[i][0], high = m.gain[i][1];
        unsigned fe = LADDER[i] >> 8, stages = LADDER[i] >> 3 & 0x1f, gain = 1;
        for (unsigned v = stages; v; v >>= 1)
            gain <<= v & 1;
        int one[2] = {(int)(low >> 8 & 0x1ff), (int)(high >> 22 & 0x1ff)};
        int two[2] = {(int)((low & 0xff) << 1 | high >> 31), (int)(high >> 13 & 0x1ff)};
        CHECK_EQ(low >> 17, LADDER[i]);
        CHECK_EQ(high & 0x1fff, 0);
        for (unsigned k = 0; k < 2; k++) {
            int shift = fe == 0x7f ? channel_shift(channel, k) : 0;
            int left = (one[k] - null1(fe, k) - shift) * (int)gain + two[k] - null2(stages, k);
            CHECK(left <= slack && left >= -slack);
        }
    }
}

static void test_calibration(void)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL, &CAL};
    for (int polarity = -1; polarity <= 1; polarity += 2) {
        reset_model();
        m.polarity = polarity;
        CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
        check_restored();
        check_offsets(&phy, 0);
        CHECK_EQ(phy.cap[0], 0xce);
        CHECK_EQ(phy.channel, 6);
        CHECK_EQ(m.gain_writes, STEPS + TOPS);
        CHECK(m.estimates < 300);
        CHECK_EQ(phy.top_done, 1u << 6);
        CHECK_EQ(m.agc_triggers, 0); /* the baseband was still off */
        CHECK_EQ(peek(0x600060C8u) & (1u << 16), 0);
        CHECK_EQ(peek(0x6000607Cu) & 0x3fff1800u, 0x38001800u);
    }
    /* Entry layout, spelled out for one step: front end 0x55, stages 7,
     * fine step 0, DC1 0x0eb/0x11e, DC2 0x105/0x102. */
    CHECK_EQ(LADDER[10], 0x5538);
    CHECK_EQ(m.gain[10][0], 0xaa70eb82u);
    CHECK_EQ(m.gain[10][1], 0xc7a04000u);
    CHECK_EQ(m.gain[STEPS][0], 0);

    /* Filter trims from RC code 40: (40 + 24) * ratio - 4, clamped. */
    CHECK_EQ(phy.rc_code, 40);
    CHECK_EQ(m.rc_starts, 1);
    CHECK_EQ(m.analog[0x67][0x14], 12);
    CHECK_EQ(m.analog[0x67][0x16], 20);
    CHECK_EQ(m.analog[0x67][0x1c], 28);
    CHECK_EQ(m.analog[0x67][0x1f], 59);

    /* The first tune to a channel measures, later ones only write. */
    unsigned estimates = m.estimates;
    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK_EQ(phy.top_done, 1u << 6 | 1u << 1);
    CHECK_EQ(m.gain_writes, STEPS + 2 * TOPS);
    CHECK(m.estimates > estimates && m.estimates < estimates + 60);
    CHECK_EQ(m.agc_triggers, 1);
    check_restored();
    estimates = m.estimates;
    unsigned lines = m.lines_set;
    CHECK_EQ(phy_tune(&phy, 6), PHY_OK);
    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK_EQ(m.gain_writes, STEPS + 4 * TOPS);
    CHECK_EQ(m.estimates, estimates);
    CHECK_EQ(m.lines_set, lines);
    CHECK_EQ(m.agc_triggers, 1);

    /* Bursts on the air: retried, the result stays exact. */
    reset_model();
    m.loud_from = 5;
    m.loud_count = 6;
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
    check_offsets(&phy, 0);
    check_restored();

    /* Means that are off by up to one unit: the offset stays
     * within two. */
    for (uint32_t seed = 1; seed <= 200; seed++) {
        reset_model();
        m.noise = seed;
        CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
        check_offsets(&phy, 2);
        check_restored();
    }
}

/* The offset moves with the channel: the highest gain is nulled again on
 * each channel, and every channel gets its own entries back. */
static void test_calibration_per_channel(void)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL, &CAL};
    for (int drift = -3; drift <= 3; drift++) {
        reset_model();
        m.drift = drift;
        CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
        check_offsets(&phy, 0);
        for (unsigned pass = 0; pass < 2; pass++)
            for (unsigned c = 1; c <= PHY_CHANNELS; c++) {
                CHECK_EQ(phy_tune(&phy, c), PHY_OK);
                check_offsets(&phy, 0);
            }
        CHECK_EQ(phy.top_done, 0x3ffe);
        check_restored();
    }

    /* A busy channel: the tune works with the general codes, not with the
     * ones of the channel before, and the next tune measures. */
    reset_model();
    m.drift = 3;
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
    m.loud_from = m.estimates;
    m.loud_count = 1000;
    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK_EQ(m.estimates, m.loud_from + 12);
    CHECK_EQ(phy.top_done, 1u << 6);
    check_restored();
    for (unsigned i = 0; i < STEPS; i++) {
        uint32_t low, high;
        rxcal_pack(&phy, 0, LADDER[i], &low, &high);
        CHECK_EQ(m.gain[i][0], low);
        CHECK_EQ(m.gain[i][1], high);
    }
    m.loud_count = 0;
    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK_EQ(phy.top_done, 1u << 6 | 1u << 1);
    check_offsets(&phy, 0);

    /* Results that are no longer valid are not used, even when the channel
     * is busy and cannot be measured again. */
    phy.top_done = 0;
    m.loud_from = m.estimates;
    m.loud_count = 1000;
    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK_EQ(phy.top_done, 0);
    for (unsigned i = 0; i < STEPS; i++) {
        uint32_t low, high;
        rxcal_pack(&phy, 0, LADDER[i], &low, &high);
        CHECK_EQ(m.gain[i][0], low);
        CHECK_EQ(m.gain[i][1], high);
    }
    m.loud_count = 0;

    /* A TX line that comes up later stops the tune before any command. */
    unsigned lines = m.lines_set;
    m.tx_line = 1;
    CHECK_EQ(phy_tune(&phy, 11), PHY_TX_NOT_OFF);
    CHECK_EQ(m.lines_set, lines);
    check_restored();

    /* A dead estimator at a later tune. */
    m.tx_line = 0;
    m.est_never = true;
    CHECK_EQ(phy_tune(&phy, 11), PHY_TIMEOUT);
    check_restored();
}

/* Each failure must end with the pbus back in work mode, no gain entry
 * written and the baseband still off. */
static void check_refused(phy_status_t want)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL, &CAL};
    CHECK_EQ(phy_start(&phy, &config, 6), want);
    check_restored();
    CHECK_EQ(m.gain_writes, 0);
    CHECK_EQ(peek(0x6002600Cu), 0);
    CHECK(!phy.started);
}

static void test_calibration_fails(void)
{
    reset_model();
    m.loud_count = 100000; /* a signal that never ends */
    check_refused(PHY_CAL_FAILED);
    CHECK_EQ(m.estimates, 12);

    reset_model();
    m.est_flat = true; /* DACs without effect */
    check_refused(PHY_CAL_FAILED);

    reset_model();
    m.est_never = true;
    check_refused(PHY_TIMEOUT);
    CHECK_EQ(m.estimates, 1);

    reset_model();
    m.line_never = true;
    check_refused(PHY_TIMEOUT);

    /* A TX line that is not zero: no command at all. */
    static const uint32_t TX[][2] = {{0x1f, 0}, {0, 1}, {0, 1u << 9}};
    for (unsigned i = 0; i < 3; i++) {
        reset_model();
        m.tx_line = TX[i][0];
        *slot(0x60006124u) = TX[i][1];
        check_refused(PHY_TX_NOT_OFF);
        CHECK_EQ(m.lines_set, 0);
        CHECK_EQ(m.estimates, 0);
    }

    /* RC counter at either end of its scale. */
    reset_model();
    m.rc_code = 0;
    check_refused(PHY_CAL_FAILED);
    reset_model();
    m.rc_code = 63;
    check_refused(PHY_CAL_FAILED);
    CHECK_EQ(m.lines_set, 0);

    /* A ladder with more front-end gains than there is room for. */
    static uint16_t wide[PHY_FE_GAINS + 1];
    for (unsigned i = 0; i <= PHY_FE_GAINS; i++)
        wide[i] = (uint16_t)(i << 8);
    phy_rx_cal_t cal = CAL;
    cal.gain = wide;
    cal.gain_count = PHY_FE_GAINS + 1;
    phy_t phy;
    phy_config_t config = {&IO, NULL, &cal};
    reset_model();
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_CAL_FAILED);
    CHECK_EQ(m.lines_set, 0);
}

static void test_never_ready(void)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL, NULL};

    /* A hop module that never moves, or stays busy. */
    reset_model();
    m.hop_dead = true;
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_NO_HOP);
    CHECK_EQ(m.hop_starts, 3);
    CHECK_EQ(peek(0x6002600Cu), 0);
    reset_model();
    m.hop_stuck = true;
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_TIMEOUT);

    reset_model();
    m.bbpll_never = true;
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_TIMEOUT);

    reset_model();
    m.busy_never = true;
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_TIMEOUT);

    reset_model();
    m.pll_never = true;
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_NO_LOCK);
    CHECK(m.pll_reads <= 100);

    reset_model();
    m.no_window = true;
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_NO_LOCK);

    reset_model();
    m.tsens_never = true;
    phy_start(&phy, &config, 6);
    CHECK_EQ(phy_temperature(&phy), PHY_TIMEOUT);
    CHECK_EQ(m.forbidden, 0);
}

int main(void)
{
    test_divider();
    test_analog_bus();
    test_start();
    test_calibration();
    test_calibration_per_channel();
    test_calibration_fails();
    test_never_ready();
    CHECK(strcmp(phy_status_name(PHY_NO_LOCK), "no lock") == 0);
    TEST_END();
}
