/* The receive PHY bring-up against a register model: MMIO words in a
 * sparse map, the two analog bus masters with their blocks, a BBPLL done
 * flag, an RF PLL band search with a lock window, the temperature
 * sensor and the baseband reset in FE 0x114 bit 23. The model counts every poll and refuses writes that would
 * start a transmission path. */
#include "test.h"
#include "../radio/phy/phy.h"
#include "../radio/phy/analog.h"
#include "../radio/phy/measured.h"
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
} m;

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
    /* The pbus command port forces RF power lines (TX among them); a
     * receive bring-up never writes it. */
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
    if (a == 0x60006104u)
        m.forbidden++;
    if (a == ANALOG_HOST0 || a == ANALOG_HOST1) {
        uint8_t block = (uint8_t)v, reg = (uint8_t)(v >> 8);
        if (!(v & ANALOG_COMMAND))
            m.forbidden++;
        CHECK_EQ(analog_host(block), a == ANALOG_HOST1);
        if (v & ANALOG_WRITE) {
            m.analog[block][reg & 63] = (uint8_t)(v >> 16);
            *slot(a) = v;
        } else {
            *slot(a) = (v & 0xffffu) | (uint32_t)analog_get(block, reg) << 16;
        }
        return;
    }
    if (a == 0x600060C8u && (v & 0x100ffu) == 0x1000fu)
        m.gain_writes++;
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

static void test_calibration(void)
{
    reset_model();
    static const phy_gain_t gain[] = {{0x00, 0x11, 0x22}, {0x53, 0x33, 0x44}};
    static const phy_gain_t six[] = {{0x45, 0x55, 0x66}};
    phy_rx_cal_t cal = {gain, 2, {0}, {0}, 0xf81f1ec2u, {1, 2, 3, 4, 5, 6, 7, 8},
                        {0xede1d5c9u, 2, 3, 4, 0xf5f5f8f8u, 6, 7, 0xfafafaf8u}};
    cal.channel_gain[6] = six;
    cal.channel_gain_count[6] = 1;
    phy_t phy;
    phy_config_t config = {&IO, NULL, &cal};
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
    CHECK_EQ(m.gain_writes, 3);
    CHECK_EQ(peek(0x6000607Cu), 0xf81f1ec2u);
    CHECK_EQ(peek(0x60006014u), 0xede1d5c9u);
    CHECK_EQ(peek(0x60006024u), 0xf5f5f8f8u);
    CHECK_EQ(peek(0x60006030u), 0xfafafaf8u);
    CHECK_EQ(peek(0x600060C8u) & (1u << 16), 0);
    CHECK_EQ(m.analog[0x67][0x14], 1);
    CHECK_EQ(m.analog[0x67][0x1f], 8);
    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK_EQ(m.gain_writes, 3);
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
    test_never_ready();
    CHECK(strcmp(phy_status_name(PHY_NO_LOCK), "no lock") == 0);
    TEST_END();
}
