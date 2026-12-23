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
    unsigned sensor_from;     /* delays when the sensor got its power */
    bool range_never;         /* its range register keeps its value */
    bool range_live;          /* the range was written with the power on */
    int window_low, window_high, search_cap;
    unsigned gain_writes;
    bool hop_low, bus_before_hop_reset;
    unsigned hop_resets;      /* low-high pulses of I2C_ANA+0x130 bit 17 */
    bool leftover;            /* the modem ran on since a chip reset ... */
    bool blocked;             /* ... and no search ends, or only a power-off helps */
    unsigned reset_at, resets_held, owned_searches, closed_at_release, power_offs, off_at;
    unsigned hop_starts, hop_busy; /* bit 8 pulses; busy reads left */
    bool hop_dead, hop_stuck;  /* module never moves; busy never clears */

    uint16_t line[6][3];       /* pbus values by block and register */
    unsigned lines_set, estimates;
    bool manual, line_never, est_never, est_flat;
    int polarity;              /* sign of the estimator against the DACs */
    unsigned loud_from, loud_count; /* estimates with a signal on the air */
    uint32_t gain[256][2];
    uint32_t tx_line;          /* what block 4 reads back, whatever resets do */
    bool tx_clears;            /* until it is set to zero by hand */
    uint8_t tsens;             /* reading of the sensor at any time, if not 0 */
    uint32_t noise;            /* random state; 0 means exact means */
    uint32_t hop_memory[256];  /* power-on contents are junk */
    bool store_dead;           /* writes to it do not land */
    unsigned store_loses;      /* neither does this one, counted from 1 */
    unsigned stores;
    bool window_falls;         /* a code lower for every 2 MHz more */
    int hop_flags;             /* lock flags after a hop start, if not 0 */
    unsigned bad_hops;         /* so many hop starts leave the PLL unlocked */
    bool hop_bad;
    unsigned unowned;          /* hop starts and lock flags without software as owner */
    unsigned free_flags;       /* lock flags read while the PLL may choose */
    unsigned break_at;         /* this read of the flags fails and spoils reg 2 */
    unsigned flag_reads, done_at;
    bool restless;             /* the PLL's choice is another one after a while */
    unsigned bad_searches;     /* so many searches never report done */
    unsigned searches, own_searches; /* the second with its own current */
    bool search_bad, hopped;
    uint8_t current;           /* what the PLL finds for itself */
    bool watch;                /* a tune by frequency is running */
    unsigned writes, foreign;  /* writes; those outside the PLL and hop module */
    unsigned early;            /* PLL writes before software owned the channel */
    unsigned owned_at;         /* delay count when it did */
    unsigned baseband_starts, loud_starts; /* enabled; enabled while not quiet */
    bool hold_never, filter_never, bssid_never; /* the write does not land */
    bool filters_first;        /* a filter closed before the hold */
    bool hold_due;             /* a reset of the front end or Bluetooth has ended */
    unsigned hold_late;        /* writes with the clocks open before the hold was back */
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

/* The code the window has moved for the divider in use. */
static int window_falls(void)
{
    uint32_t n = (uint32_t)m.analog[0x63][3] << 16 | (uint32_t)m.analog[0x63][4] << 8 | m.analog[0x63][5];
    int mhz = (int)(((n + (32u << 16)) * 30ull + 0x8000) >> 16);
    return m.window_falls ? (2484 - mhz) / 2 : 0;
}

/* The PLL uses reg 2 bits 3:0 when bit 7 is set, else its own choice. The
 * lock window moves with the current, by two codes a step here. */
static int window_shift(void)
{
    uint8_t mode = m.analog[0x62][2];
    int used = mode & 0x80 ? mode & 15 : m.current;
    return 2 * (m.current - used) + window_falls();
}

static uint8_t analog_get(uint8_t block, uint8_t reg)
{
    if (block == 0x62 && reg == 7) {
        m.pll_reads++;
        uint8_t top = (uint8_t)(((m.search_cap + window_falls()) >> 8 & 1) << 2);
        m.done_at = m.delays;
        return top | ((!m.pll_never && !m.search_bad && m.pll_reads >= 3) ? 3 : 1);
    }
    if (block == 0x62 && reg == 5)
        return (uint8_t)(m.search_cap + window_falls());
    if (block == 0x62 && reg == 6) {
        uint8_t mode = m.analog[0x62][2];
        uint8_t own = m.restless && m.delays != m.done_at ? (m.current - 3) & 15 : m.current;
        return mode & 0x80 ? mode & 15 : own;
    }
    if (block == 0x62 && reg == 0x0c) {
        int cap = m.analog[0x62][1] | (m.analog[0x62][2] & 0x10) << 4, shift = window_shift();
        m.unowned += !(peek(0x6000E0C4u) >> 25 & 1);
        m.free_flags += !(m.analog[0x62][2] & 0x80);
        if (++m.flag_reads == m.break_at) {
            m.analog[0x62][2] ^= 0x83;
            return 14;
        }
        if (m.no_window)
            return 2;
        if (m.hop_bad && m.hopped)
            return 4;
        if (m.hop_flags && m.hopped)
            return (uint8_t)m.hop_flags;
        return cap <= m.window_low + shift ? 6 : cap >= m.window_high + shift ? 10 : 2;
    }
    return m.analog[block][reg & 63];
}

/* Clocked, powered by software and in the range that has offset 0. */
static bool sensor_runs(void)
{
    return peek(0x60008904u) >> 29 & 1 && (peek(0x60008850u) >> 22 & 3) == 3 &&
           (peek(0x60008854u) >> 12 & 3) == 1 && (m.analog[0x69][6] & 15) == 15;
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
    bool loud = m.estimates >= m.loud_from && m.estimates < m.loud_from + m.loud_count;
    int32_t dc[2];
    int64_t power = loud ? 90000 : 200;
    for (unsigned k = 0; k < 2; k++) {
        int first = m.line[2 + k][1] - null1(fe, k), second = m.line[2 + k][2] - null2(stages, k);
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
#if PHY_TRANSMIT
    if (m.manual && block > 3 && !value) { /* phy_tx_off by hand */
        if (m.tx_clears)
            m.tx_line = 0;
        return;
    }
#endif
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
    if (a == 0x6000E0C0u)
        return m.hop_memory[peek(0x6000E0C4u) & 0xff];
    if (a == 0x60006120u)
        return *p | m.tx_line;
    if (a == 0x60006110u && m.line_never)
        return *p | 1u << 31;
    if (a == ANALOG_CONF0)
        return m.bbpll_never ? *p & ~(1u << 24) : *p | 1u << 24;
    if (a == 0x60008850u) {
        if (m.tsens_never || !(*p & 1u << 24) || !sensor_runs())
            return *p & ~0x1ffu;
        return (*p & ~0x1ffu) | 1u << 8 | (m.tsens ? m.tsens : m.delays - m.sensor_from < 300 ? 0x20u : 0x57u);
    }
    return *p;
}

/* Transmitter forced off, PA steps closed, no address filter on. */
static bool held(void)
{
    return (peek(0x60006110u) >> 10 & 3) == 2 && !(peek(0x6000610Cu) & 0x14u);
}

static bool quiet(void)
{
    bool on = false;
    for (unsigned i = 0; i < 4; i++)
        on |= (peek(0x60033064u + 8 * i) | peek(0x60033024u + 8 * i)) >> 16 & 1;
    return held() && !on;
}

/* What a reset of the modem and of the MAC leaves. */
static void modem_reset(void)
{
    *slot(0x60006110u) = 0x50;
    *slot(0x6000610Cu) = 0x7fff9fffu;
}

static void mac_reset(void)
{
    *slot(0x60033064u) = 0x1ffffu;
    *slot(0x60033024u) = 0x1ffffu;
}

static void reg_write(void *context, uint32_t a, uint32_t v)
{
    (void)context;
    uint32_t old = *slot(a);
    bool clocked = peek(0x60026014u) & 0x31FCFu, hold = a == 0x60006110u || a == 0x6000610Cu;
    if (m.hold_due && clocked && !hold)
        m.hold_late++;
    if (hold && !clocked)
        return; /* the front end has no clock: the write is lost */
    if (a == 0x60026018u && old & ~v & 0x2A1Fu & ~(1u << 2))
        m.hold_due = true;
    if (a == 0x6002600Cu && v & 2 && !(old & 2)) {
        m.baseband_starts++;
        m.loud_starts += !quiet();
    }
    if (a == 0x60026018u && v & ~old) { /* a reset with the baseband on */
        m.loud_starts += peek(0x6002600Cu) >> 1 & 1;
        if (v & ~old & 0x2A1Fu & ~(1u << 2))
            modem_reset();
        if (v & ~old & 1u << 2)
            mac_reset();
    }
    /* A reset must cover all of the modem, last, and end with closed clocks. */
    if (a == 0x60026018u && (v & 0x3E1Fu) == 0x3E1Fu && (old & 0x3E1Fu) != 0x3E1Fu)
        m.reset_at = m.delays;
    if (a == 0x60026018u && (old & 0x3E1Fu) == 0x3E1Fu && !(v & 0x3E1Fu)) {
        bool held = m.delays - m.reset_at >= 10, closed = !(peek(0x60026014u) & 0x31FCFu);
        m.resets_held += held;
        m.closed_at_release += closed;
        if (held && closed)
            m.leftover = false;
    }
    if (a == 0x60026014u && v & ~old & 0x31FCFu && !(peek(0x60026018u) & 0x3E1Fu) &&
        !(peek(0x6000E0C4u) >> 25 & 1) && m.resets_held)
        m.forbidden++; /* the Bluetooth core runs and owns the channel */
    if (a == 0x60008090u && v & ~old & 1u << 17)
        m.off_at = m.delays;
    if (a == 0x60008090u && old & ~v & 1u << 17 && m.delays - m.off_at >= 5000 &&
        m.analog[0x6A][0] == 0x77 && peek(0x60008094u) >> 28 & 1) {
        m.power_offs++;
        m.blocked = false;
    }
    if (a == 0x60008850u && v & ~old & 3u << 22)
        m.sensor_from = m.delays;
    if (a == 0x60006110u && m.hold_never)
        v &= ~(3u << 10);
    bool address = a >= 0x60033064u && a <= 0x6003307Cu, bssid = a >= 0x60033024u && a <= 0x6003303Cu;
    if ((address || bssid) && !(v >> 16 & 1) && old >> 16 & 1) {
        m.filters_first |= !held();
        if (address ? m.filter_never : m.bssid_never)
            v = old;
    }
    if (m.manual && !manual_allowed(a))
        m.forbidden++;
    m.writes++;
    if (a >= 0x60007000u && a < 0x60008000u)
        m.forbidden++; /* the eFuse controller */
    if (m.watch) {
        if (a == 0x6000E0C4u && v >> 25 & 1 && !(old >> 25 & 1))
            m.owned_at = m.delays;
        bool pll = a == ANALOG_HOST1 && ((v & 0xff) == 0x62 || (v & 0xff) == 0x63);
        if (!pll && a != ANALOG_GATE && a != ANALOG_ENABLE && a != 0x6000E0C4u &&
            a != 0x6000E148u && a != 0x6000E150u && a != 0x6000E168u)
            m.foreign++;
        if (pll && v & ANALOG_WRITE &&
            (!(peek(0x6000E0C4u) >> 25 & 1) || m.delays < m.owned_at + 2))
            m.early++;
    }
    if (a == 0x6000E0C4u && v & 1u << 8 && !(*slot(a) & 1u << 8)) {
        m.hop_starts++;
        m.hop_busy = 2;
        m.unowned += !(v >> 25 & 1);
        m.hop_bad = m.bad_hops > 0;
        m.bad_hops -= m.hop_bad;
        const uint32_t *w = &m.hop_memory[3 * (v >> 1 & 0x7f)];
        m.hopped = true;
        if (3 * (v >> 1 & 0x7f) + 2 < 256) {
            m.analog[0x62][1] = (uint8_t)w[0];
            m.analog[0x62][2] = (uint8_t)(w[0] >> 8);
            for (unsigned i = 0; i < 3; i++)
                m.analog[0x63][3 + i] = (uint8_t)(w[1] >> (16 - 8 * i));
        }
        if (!m.hop_dead)
            *slot(0x6000E170u) = (*slot(0x6000E170u) & ~0x00fe0000u) | (v & 0xfeu) << 16;
    }
    if (a == 0x6000E0C4u && v & 1u << 9 && !(old & 1u << 9) && ++m.stores != m.store_loses &&
        !m.store_dead)
        m.hop_memory[v & 0xff] = peek(0x6000E148u);
    if (a == 0x6000E130u) {
        if (!(v & 1u << 17))
            m.hop_low = true;
        else if (m.hop_low) {
            m.hop_low = false;
            m.hop_resets++;
            if (!(peek(0x60026014u) & 1))
                m.forbidden++; /* a reset without a clock */
            *slot(0x6000E0C4u) &= ~(1u << 25);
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
            if (block == 0x62 && reg == 0 && (data & 0x60) == 0x60 &&
                !(m.analog[0x62][0] & 0x20)) {
                /* a search begins */
                m.searches++;
                m.own_searches += !(m.analog[0x62][2] & 0x80);
                m.pll_reads = 0;
                m.hopped = false;
                m.search_bad = m.bad_searches || m.leftover || m.blocked;
                m.bad_searches -= m.bad_searches > 0;
                m.owned_searches += peek(0x6000E0C4u) >> 25 & 1;
            }
            if (block == 0x69 && reg == 6) {
                m.range_live |= (peek(0x60008850u) >> 22 & 3) == 3;
                if (m.range_never)
                    return;
            }
            m.analog[block][reg & 63] = data;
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
    if (held())
        m.hold_due = false;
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
    m.current = 7;
    m.analog[0x62][2] = 0x88;     /* its reset value on the chip */
    for (unsigned i = 0; i < 256; i++)
        m.hop_memory[i] = 0x5a5a5a5au ^ i;
    m.polarity = 1;
    m.line[0][1] = m.line[1][1] = 0;
    modem_reset();
    mac_reset();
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
    /* The formula in 64 bits, for all the hop memory has. */
    for (unsigned mhz = PHY_HOP_LOW; mhz <= PHY_HOP_HIGH; mhz++)
        CHECK_EQ(phy_divider(mhz), (uint32_t)(((uint64_t)mhz << 16) / 30u) - (32u << 16));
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
    phy_config_t config = {&IO, NULL};
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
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
        if (f->address == 0x6000E0C4u || f->address == 0x60006114u ||
            f->address == 0x600060C8u)
            continue; /* retuned, self-clearing, gain memory port */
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
    CHECK_EQ(m.gain_writes, PHY_GAINS);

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

/* Gain of a code in 0.01 dB, from the measurements in notes/phy.md. */
static int measured_gain(uint16_t code)
{
    static const int16_t FRONT[][2] = {
        {0x34, -2902}, {0x50, -2261}, {0x70, -1823}, {0x7a, -479}, {0x7e, 0},
    };
    static const int16_t STAGES[][2] = {{0, 0}, {1, 608}, {3, 1210}, {0x13, 1800}};
    static const int16_t FINE[] = {0, 102, 201, 300, 399, 494};
    int gain = 0;
    unsigned known = 0;
    for (unsigned i = 0; i < 5; i++)
        if (FRONT[i][0] == code >> 8)
            gain += FRONT[i][1], known++;
    for (unsigned i = 0; i < 4; i++)
        if (STAGES[i][0] == (code >> 3 & 31))
            gain += STAGES[i][1], known++;
    CHECK_EQ(known, 2);
    CHECK((code & 7) < 6);
    return gain + FINE[code & 7];
}

static void test_ladder(void)
{
    int top = measured_gain(rxcal_ladder(PHY_GAINS - 1));
    CHECK_EQ(rxcal_ladder(PHY_GAINS - 1), 0x7e9d);
    CHECK_EQ(top, 2294);
    for (unsigned i = 0; i < PHY_GAINS; i++) {
        uint16_t code = rxcal_ladder(i);
        /* Bit 4 set: the others are not understood. Bit 0 clear: it would
         * also drive the baseband line. */
        CHECK_EQ(code >> 8 & 0x11, 0x10);
        if (i <= 30) { /* the weakest gain that is known */
            CHECK_EQ(code, 0x3400);
            continue;
        }
        int off = measured_gain(code) - top + 100 * (int)(PHY_GAINS - 1 - i);
        CHECK(off >= -60 && off <= 60);
        CHECK(measured_gain(code) > measured_gain(rxcal_ladder(i - 1)));
    }
}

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
    CHECK_EQ(phy->fe_count, 5);
    CHECK_EQ(phy->bb_count, 4);
    for (unsigned i = 0; i < PHY_GAINS; i++) {
        uint32_t low = m.gain[i][0], high = m.gain[i][1];
        unsigned fe = rxcal_ladder(i) >> 8, stages = rxcal_ladder(i) >> 3 & 0x1f, gain = 1;
        for (unsigned v = stages; v; v >>= 1)
            gain <<= v & 1;
        int one[2] = {(int)(low >> 8 & 0x1ff), (int)(high >> 22 & 0x1ff)};
        int two[2] = {(int)((low & 0xff) << 1 | high >> 31), (int)(high >> 13 & 0x1ff)};
        CHECK_EQ(low >> 17, rxcal_ladder(i));
        CHECK_EQ(high & 0x1fff, 0);
        for (unsigned k = 0; k < 2; k++) {
            int left = (one[k] - null1(fe, k)) * (int)gain + two[k] - null2(stages, k);
            CHECK(left <= slack && left >= -slack);
        }
    }
}

static void test_calibration(void)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL};
    for (int polarity = -1; polarity <= 1; polarity += 2) {
        reset_model();
        m.polarity = polarity;
        CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
        check_restored();
        check_offsets(&phy, 0);
        CHECK_EQ(phy.cap[0], 0xce);
        CHECK_EQ(phy.channel, 6);
        CHECK_EQ(m.gain_writes, PHY_GAINS);
        CHECK(m.estimates < 300);
        CHECK_EQ(peek(0x600060C8u) & (1u << 16), 0);
        CHECK_EQ(peek(0x6000607Cu) & 0x3fff1800u, 0x38001800u);
    }
    /* Entry layout, spelled out for one step: front end 0x7e, stages
     * 0x13, fine step 0, DC1 0x0e9/0x11f, DC2 0x105/0x102. */
    CHECK_EQ(m.gain[77][0], 0xfd30e982u);
    CHECK_EQ(m.gain[77][1], 0xc7e04000u);
    CHECK_EQ(m.gain[PHY_GAINS][0], 0);

    static const uint8_t TRIM[8] = {0x14, 0x15, 0x16, 0x17, 0x1c, 0x1d, 0x1e, 0x1f};
    for (unsigned i = 0; i < 8; i++)
        CHECK_EQ(m.analog[0x67][TRIM[i]], 32);

    /* No calibration work on a retune. */
    unsigned estimates = m.estimates, lines = m.lines_set;
    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK_EQ(m.gain_writes, PHY_GAINS);
    CHECK_EQ(m.estimates, estimates);
    CHECK_EQ(m.lines_set, lines);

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

/* Each failure must end with the pbus back in work mode, no gain entry
 * written and the baseband still off. */
static void check_refused(phy_status_t want)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL};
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
    CHECK_EQ(m.estimates, 24); /* 12 in each of two starts */

    reset_model();
    m.est_flat = true; /* DACs without effect */
    check_refused(PHY_CAL_FAILED);

    reset_model();
    m.est_never = true;
    check_refused(PHY_TIMEOUT);
    CHECK_EQ(m.estimates, 2);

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
}

static void test_never_ready(void)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL};

    /* A hop module that never moves, or stays busy. */
    reset_model();
    m.hop_dead = true;
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_NO_HOP);
    CHECK_EQ(m.hop_starts, 6); /* three tries, and again after a power-off */
    CHECK_EQ(phy.restarts, 1);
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
    CHECK_EQ(phy.tsens_raw, 0);
    m.tsens_never = false;
    CHECK_EQ(phy_temperature(&phy), PHY_OK);
    CHECK_EQ(phy.tsens_raw, 0x57);
    m.tsens_never = true; /* an old reading does not survive a failure */
    CHECK_EQ(phy_temperature(&phy), PHY_TIMEOUT);
    CHECK_EQ(phy.tsens_raw, 0);
    CHECK_EQ(m.forbidden, 0);
}

/* Everything the model holds apart from the PLL and the hop module. */
static uint32_t rest(void)
{
    uint32_t sum = 0;
    for (unsigned i = 0; i < m.used; i++)
        if (m.addr[i] < 0x6000E000u || m.addr[i] >= 0x6000F000u)
            sum = (sum ^ m.addr[i] ^ m.value[i]) * 16777619u;
    for (unsigned b = 0x60; b < 0x70; b++)
        for (unsigned r = 0; r < 64; r++)
            if (b != 0x62 && b != 0x63)
                sum = (sum ^ m.analog[b][r]) * 16777619u;
    return sum;
}

static void test_tune_mhz(void)
{
    static const struct { unsigned mhz; uint32_t divider; } AT[] = {
        {2402, 0x301111}, {2426, 0x30dddd}, {2480, 0x32aaaa}, {2441, 0x315dddu},
        {2482, 0x32bbbb}, /* Bluetooth LE channel 39 is received from here */
    };
    reset_model();
    phy_t phy;
    phy_config_t config = {&IO, NULL};
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
    uint32_t before = rest();
    for (unsigned i = 0; i < sizeof AT / sizeof *AT; i++) {
        unsigned d = AT[i].mhz - 2400, starts = m.hop_starts;
        phy.channel = 6;
        *slot(0x6000E0C4u) &= ~(1u << 25);
        m.search_cap = 0xcc + (int)i;
        m.window_low = 0xc0 + (int)i;
        m.window_high = 0xd0 + (int)i;
        m.delays = 0;
        m.watch = true;
        CHECK_EQ(phy_tune_mhz(&phy, AT[i].mhz), PHY_OK);
        m.watch = false;
        CHECK_EQ(phy.channel, 0);
        CHECK_EQ((uint32_t)m.analog[0x63][3] << 16 | (uint32_t)m.analog[0x63][4] << 8 |
                 m.analog[0x63][5], AT[i].divider);
        CHECK_EQ(m.analog[0x62][1], 0xc8 + i);
        CHECK_EQ(phy.cap[0], 0xc8 + i);
        CHECK_EQ(phy.cap[6], 0xce);
        CHECK_EQ(m.analog[0x62][2] & 0x80, 0x80);
        CHECK_EQ(peek(0x6000E0C4u), 0xc3422800u | 2 * d);
        CHECK_EQ(peek(0x6000E150u) >> 20 & 0x1ff, AT[i].mhz - 2144);
        CHECK_EQ(peek(0x6000E168u) & 0xff00ff00u, d << 24 | 0xff00u);
        CHECK_EQ(peek(0x6000E14Cu) >> 24, 0xff);
        CHECK_EQ(peek(0x6000E170u) >> 17 & 0x7f, d);
        CHECK_EQ(m.hop_memory[3 * d], 0x8700u | (0xc8 + i));
        CHECK_EQ(m.hop_memory[3 * d + 1], AT[i].divider);
        CHECK_EQ(m.hop_memory[3 * d + 2], 0);
        CHECK_EQ(m.hop_starts, starts + 1);
    }
    CHECK_EQ(rest(), before);
    CHECK_EQ(m.foreign, 0);
    CHECK_EQ(m.early, 0);
    CHECK_EQ(m.forbidden, 0);

    /* Out of range: nothing is written and the channel stays known. */
    phy.channel = 6;
    unsigned writes = m.writes;
    CHECK_EQ(phy_tune_mhz(&phy, 2401), PHY_BAD_CHANNEL);
    CHECK_EQ(phy_tune_mhz(&phy, 2483), PHY_BAD_CHANNEL);
    CHECK_EQ(phy_tune_mhz(&phy, 0), PHY_BAD_CHANNEL);
    CHECK_EQ(phy_tune(&phy, 14), PHY_BAD_CHANNEL);
    CHECK_EQ(m.writes, writes);
    CHECK_EQ(phy.channel, 6);

    /* Failures: the channel is unknown and software keeps the choice. */
    m.no_window = true;
    CHECK_EQ(phy_tune_mhz(&phy, 2402), PHY_NO_LOCK);
    CHECK_EQ(phy.channel, 0);
    CHECK_EQ(peek(0x6000E0C4u) >> 25 & 1, 1);
    m.no_window = false;
    m.hop_dead = true;
    CHECK_EQ(phy_tune_mhz(&phy, 2404), PHY_NO_HOP);
    m.hop_dead = false;
    m.hop_stuck = true;
    CHECK_EQ(phy_tune_mhz(&phy, 2404), PHY_TIMEOUT);
    m.hop_stuck = false;
    m.busy_never = true;
    CHECK_EQ(phy_tune_mhz(&phy, 2404), PHY_TIMEOUT);
    m.busy_never = false;

    /* Back on a Wi-Fi channel. When that tune fails software keeps the choice. */
    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK_EQ(phy.channel, 1);
    CHECK_EQ(peek(0x6000E0C4u), 0xc1422818u);
    CHECK_EQ(peek(0x6000E168u) & 0xff00ff00u, 0x0c001700u);
    CHECK_EQ(phy_tune_mhz(&phy, 2480), PHY_OK);
    m.no_window = true;
    CHECK_EQ(phy_tune(&phy, 1), PHY_NO_LOCK);
    CHECK_EQ(peek(0x6000E0C4u) >> 25 & 1, 1);
    m.no_window = false;

    /* phy_stop leaves the bit set; a good start clears it. */
    phy_stop(&phy);
    CHECK_EQ(peek(0x6000E0C4u) >> 25 & 1, 1);
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
    CHECK_EQ(peek(0x6000E0C4u), 0xc142284au);
}

static bool holds_junk(unsigned mhz)
{
    unsigned i = 3 * (mhz - 2400);
    return m.hop_memory[i] == (0x5a5a5a5au ^ i) && m.hop_memory[i + 1] == (0x5a5a5a5au ^ (i + 1)) &&
           m.hop_memory[i + 2] == (0x5a5a5a5au ^ (i + 2));
}

static void test_hop_fill(void)
{
    static const struct { unsigned first, last, step; } PLAN[] = {{2402, 2482, 2}, {2400, 2484, 1}, {2404, 2404, 5}};
    phy_t phy;
    phy_config_t config = {&IO, NULL};
    for (unsigned p = 0; p < sizeof PLAN / sizeof *PLAN; p++) {
        reset_model();
        CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
        for (unsigned i = 0; i < 256; i++)
            m.hop_memory[i] = 0x5a5a5a5au ^ i;
        uint32_t before = rest();
        unsigned starts = m.hop_starts, searches = m.searches;
        m.window_falls = m.watch = true;
        m.delays = 0;
        phy.tx = &phy; /* a vouched power ends here */
        CHECK_EQ(phy_hop_fill(&phy, PLAN[p].first, PLAN[p].last, PLAN[p].step), PHY_OK);
        m.watch = false;
        unsigned filled = 0;
        for (unsigned mhz = 2400; mhz <= 2484; mhz++) {
            if (mhz < PLAN[p].first || mhz > PLAN[p].last || (mhz - PLAN[p].first) % PLAN[p].step) {
                CHECK(holds_junk(mhz));
                continue;
            }
            unsigned d = mhz - 2400, cap = 0xce + (2484 - mhz) / 2;
            filled++;
            CHECK_EQ(m.hop_memory[3 * d], (0x87u | (cap >> 8) << 4) << 8 | (cap & 0xff));
            CHECK_EQ(m.hop_memory[3 * d + 1], phy_divider(mhz));
            CHECK_EQ(m.hop_memory[3 * d + 2], 0);
        }
        CHECK_EQ(m.searches, searches + filled);
        CHECK_EQ(m.hop_starts, starts); /* the core will do that */
        CHECK(!phy.tx);
        CHECK(held());
        CHECK_EQ(phy.channel, 0);
        CHECK_EQ(peek(0x6000E0C4u) & ~0xffu, 0xc1422800u); /* the core owns it, steps as they were */
        CHECK_EQ(rest(), before);
        CHECK_EQ(m.foreign, 0);
        CHECK_EQ(m.early, 0);
        CHECK_EQ(m.forbidden, 0);
    }
    /* Out of range: nothing is written. */
    phy.channel = 6;
    unsigned writes = m.writes;
    CHECK_EQ(phy_hop_fill(&phy, 2399, 2484, 1), PHY_BAD_CHANNEL);
    CHECK_EQ(phy_hop_fill(&phy, 2400, 2485, 1), PHY_BAD_CHANNEL);
    CHECK_EQ(phy_hop_fill(&phy, 2404, 2402, 1), PHY_BAD_CHANNEL);
    CHECK_EQ(phy_hop_fill(&phy, 2402, 2404, 0), PHY_BAD_CHANNEL);
    CHECK_EQ(phy_hop_fill(&phy, 2402, 2404, ~0u), PHY_BAD_CHANNEL);
    CHECK_EQ(m.writes, writes);
    CHECK_EQ(phy.channel, 6);
    /* Failures leave the choice with software. Each word of the last entry
     * is missed if it does not land. */
    for (unsigned word = 1; word <= 3; word++) {
        for (unsigned i = 0; i < 256; i++)
            m.hop_memory[i] = 0x5a5a5a5au ^ i;
        m.stores = 0;
        m.store_loses = 6 + word;
        CHECK_EQ(phy_hop_fill(&phy, 2402, 2406, 2), PHY_NO_HOP);
        CHECK_EQ(peek(0x6000E0C4u) >> 25 & 1, 1);
    }
    m.store_loses = 0;
    m.no_window = true;
    CHECK_EQ(phy_hop_fill(&phy, 2402, 2482, 2), PHY_NO_LOCK);
    CHECK_EQ(peek(0x6000E0C4u) >> 25 & 1, 1);
    m.no_window = false;
    m.busy_never = true;
    CHECK_EQ(phy_hop_fill(&phy, 2402, 2482, 2), PHY_TIMEOUT);
    m.busy_never = false;
    /* And back to Wi-Fi. */
    CHECK_EQ(phy_hop_fill(&phy, 2402, 2482, 2), PHY_OK);
    m.window_falls = false;
    CHECK_EQ(phy_tune(&phy, 6), PHY_OK);
    CHECK_EQ(peek(0x6000E0C4u), 0xc142284au);
}

static void test_pll(void)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL};

    /* The PLL's own current is fixed with all four bits, whatever the
     * register held, and the window is searched again with it. */
    for (unsigned c = 0; c < 16; c++) {
        reset_model();
        m.current = (uint8_t)c;
        CHECK_EQ(phy_start(&phy, &config, 1), PHY_OK);
        CHECK_EQ(phy.pll_current, c);
        CHECK_EQ(m.analog[0x62][2], 0x80 | c);
        CHECK_EQ(phy.cap[1], 0xce);
        CHECK_EQ(phy.pll_retries, 0);
        CHECK_EQ(m.searches, 4); /* current, channel, quiet, channel */
        CHECK_EQ(m.own_searches, 1);
        /* The memory entry of 2412 MHz, and no other. */
        CHECK_EQ(m.hop_memory[36], 0x80ceu | c << 8);
        CHECK_EQ(m.hop_memory[37], 0x306666);
        CHECK_EQ(m.hop_memory[38], 0);
        for (unsigned i = 0; i < 256; i++)
            if (i < 36 || i > 38)
                CHECK_EQ(m.hop_memory[i], 0x5a5a5a5au ^ i);
    }
    /* The current stays when the PLL would now choose another one; a new
     * start asks again. The window follows the temperature. */
    m.current = 6;
    m.window_low += 9;
    m.window_high += 9;
    CHECK_EQ(phy_tune(&phy, 13), PHY_OK);
    CHECK_EQ(phy.pll_current, 15);
    CHECK_EQ(phy.cap[13], 0xce + 9 - 18);
    CHECK_EQ(m.hop_memory[216], 0x8f00u | phy.cap[13]);
    CHECK_EQ(m.hop_memory[217], 0x326666);
    CHECK_EQ(phy_start(&phy, &config, 13), PHY_OK);
    CHECK_EQ(phy.pll_current, 6);

    /* Codes have nine bits. */
    reset_model();
    m.window_low = 0xfa;
    m.window_high = 0x108;
    m.search_cap = 0x103;
    CHECK_EQ(phy_start(&phy, &config, 1), PHY_OK);
    CHECK_EQ(phy.cap[1], 0x101);
    CHECK_EQ(phy.cap_low[1], 0xfa);
    CHECK_EQ(phy.cap_high[1], 0x108);
    CHECK_EQ(m.analog[0x62][1], 0x01);
    CHECK_EQ(m.analog[0x62][2], 0x97);
    CHECK_EQ(m.hop_memory[36], 0x9701);

    /* A search that ends beside the window finds the same middle. */
    static const int BESIDE[] = {0xc8, 0xc0, 0xd4, 0xe0};
    for (unsigned i = 0; i < sizeof BESIDE / sizeof *BESIDE; i++) {
        reset_model();
        m.search_cap = BESIDE[i];
        CHECK_EQ(phy_start(&phy, &config, 1), PHY_OK);
        CHECK_EQ(phy.cap[1], 0xce);
        CHECK_EQ(phy.cap_low[1], 0xc8);
        CHECK_EQ(phy.cap_high[1], 0xd4);
        CHECK_EQ(phy.pll_retries, 0);
    }
    /* Too far away, or no edge inside the range of codes. */
    static const struct { int search, low, high; } NONE[] = {
        {0x70, 0xc8, 0xd4}, {0x130, 0xc8, 0xd4}, {0x10, -1, 0x18}, {0x1f0, 0x1e8, 512},
        {0xd0, 0xc8, 0xc9},
    };
    for (unsigned i = 0; i < sizeof NONE / sizeof *NONE; i++) {
        reset_model();
        m.search_cap = NONE[i].search;
        m.window_low = NONE[i].low;
        m.window_high = NONE[i].high;
        CHECK_EQ(phy_start(&phy, &config, 1), PHY_NO_LOCK);
        CHECK_EQ(phy.pll_retries, 4);
        CHECK_EQ(m.searches, 8); /* the current and three tries, twice */
        CHECK_EQ(m.own_searches, 2);
        CHECK_EQ(phy.restarts, 1);
        CHECK_EQ(peek(0x6002600Cu), 0);
        CHECK(!phy.started);
    }

    /* A search that fails is repeated and counted, at most twice. */
    static const struct { unsigned bad, retries, restarts; } AGAIN[] = {
        {1, 1, 0}, {2, 2, 0}, {3, 2, 1}, {5, 4, 1}, {6, 4, 1},
    };
    for (unsigned i = 0; i < sizeof AGAIN / sizeof *AGAIN; i++) {
        reset_model();
        m.bad_searches = AGAIN[i].bad;
        CHECK_EQ(phy_start(&phy, &config, 1), AGAIN[i].bad < 6 ? PHY_OK : PHY_NO_LOCK);
        CHECK_EQ(phy.pll_retries, AGAIN[i].retries);
        CHECK_EQ(phy.restarts, AGAIN[i].restarts);
        CHECK_EQ(m.power_offs, AGAIN[i].restarts);
    }
    reset_model();
    CHECK_EQ(phy_start(&phy, &config, 1), PHY_OK);
    m.bad_searches = 1;
    CHECK_EQ(phy_tune(&phy, 6), PHY_OK);
    m.bad_searches = 2;
    CHECK_EQ(phy_tune_mhz(&phy, 2426), PHY_OK);
    CHECK_EQ(phy.pll_retries, 3);
    CHECK_EQ(m.hop_memory[78], 0x87ce);
    CHECK_EQ(m.hop_memory[79], 0x30dddd);
    /* A hop start with somebody else's entry leaves another current. The next
     * search must not use it. */
    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK_EQ(phy.cap[1], 0xce);
    for (unsigned c = 0; c < 16; c++) {
        m.analog[0x62][2] = (uint8_t)(c | (c & 1) << 7 | 0x10);
        CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
        CHECK_EQ(phy.cap[1], 0xce);
        CHECK_EQ(m.analog[0x62][2], 0x87);
    }
    /* A failed tune leaves no channel behind. */
    CHECK_EQ(phy_tune(&phy, 6), PHY_OK);
    CHECK_EQ(phy.channel, 6);
    m.bad_searches = 3;
    CHECK_EQ(phy_tune(&phy, 1), PHY_NO_LOCK);
    CHECK_EQ(phy.channel, 0);

    /* What the hop start left is looked at, not assumed. */
    m.store_dead = true;
    CHECK_EQ(phy_tune(&phy, 11), PHY_NO_LOCK);
    CHECK_EQ(phy.channel, 0);
    CHECK_EQ(phy_tune_mhz(&phy, 2480), PHY_NO_LOCK);
    /* One wrong value at a time, in the entry of channel 11. */
    CHECK_EQ(m.hop_memory[186], 0x5a5a5a5au ^ 186);
    static const uint32_t WRONG[][2] = {
        {0x87cd, 0x321111}, {0x86ce, 0x321111}, {0x97ce, 0x321111}, {0x07ce, 0x321111},
        {0x87ce, 0x331111}, {0x87ce, 0x321211}, {0x87ce, 0x321112}, {0x87ce, 0x321111},
    };
    for (unsigned i = 0; i < sizeof WRONG / sizeof *WRONG; i++) {
        m.hop_memory[186] = WRONG[i][0];
        m.hop_memory[187] = WRONG[i][1];
        CHECK_EQ(phy_tune(&phy, 11), i == 7 ? PHY_OK : PHY_NO_LOCK);
        CHECK_EQ(phy.channel, i == 7 ? 11 : 0);
    }
    m.store_dead = false;
    for (int f = 4; f <= 8; f += 4) {
        m.hop_flags = f;
        CHECK_EQ(phy_tune(&phy, 1), PHY_NO_LOCK);
        CHECK_EQ(phy_tune_mhz(&phy, 2402), PHY_NO_LOCK);
    }
    CHECK_EQ(peek(0x6000E0C4u) >> 25 & 1, 1); /* not handed to the Bluetooth core */
    m.hop_flags = 2; /* not a lock flag */
    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK_EQ(m.forbidden, 0);
}

/* The PLL's choice counts at the end of its search only, and no window is
 * looked for before it is held. */
static void test_held_current(void)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL};
    for (unsigned c = 0; c < 16; c++) {
        reset_model();
        m.current = (uint8_t)c;
        m.restless = true;
        CHECK_EQ(phy_start(&phy, &config, 1), PHY_OK);
        CHECK_EQ(phy.pll_current, c);
        CHECK_EQ(m.free_flags, 0);
        CHECK_EQ(m.unowned, 0);
        CHECK_EQ(phy.pll_retries, 0);
        CHECK_EQ(phy.hop_repeats, 0);
        /* A walk that breaks off, at any place of the first window after the
         * look at the search's own code. The next try has the same current,
         * though reg 2 was spoiled. */
        for (unsigned at = 2; at <= 12; at++) {
            reset_model();
            m.current = (uint8_t)c;
            m.break_at = at;
            CHECK_EQ(phy_start(&phy, &config, 1), PHY_OK);
            CHECK_EQ(phy.pll_retries, 1);
            CHECK_EQ(phy.restarts, 0);
            CHECK_EQ(phy.pll_current, c);
            CHECK_EQ(phy.cap[1], 0xce);
            CHECK_EQ(m.own_searches, 1);
            CHECK_EQ(m.searches, 5);
            CHECK_EQ(m.free_flags, 0);
        }
    }
}

/* One hop start may leave the PLL unlocked; a second one in a row may not.
 * The Bluetooth core has the channel only after the PLL stood. */
static void test_hop_repeat(void)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL};
    reset_model();
    CHECK_EQ(phy_start(&phy, &config, 1), PHY_OK);
    CHECK_EQ(m.hop_starts, 1);
    for (unsigned bad = 0; bad <= 2; bad++)
        for (unsigned way = 0; way < 2; way++) {
            unsigned starts = m.hop_starts, repeats = phy.hop_repeats, searches = m.searches;
            m.bad_hops = bad;
            phy_status_t s = way ? phy_tune_mhz(&phy, 2480) : phy_tune(&phy, 6);
            CHECK_EQ(s, bad < 2 ? PHY_OK : PHY_NO_LOCK);
            CHECK_EQ(m.hop_starts, starts + (bad ? 2 : 1));
            CHECK_EQ(phy.hop_repeats, repeats + (bad > 0));
            CHECK_EQ(m.searches, searches + 1);
            CHECK_EQ(peek(0x6000E0C4u) >> 25 & 1, way || bad == 2);
            CHECK_EQ(phy.channel, way || bad == 2 ? 0 : 6);
        }
    CHECK_EQ(m.unowned, 0);
    /* A start counts them across its one restart. */
    reset_model();
    m.bad_hops = 3;
    CHECK_EQ(phy_start(&phy, &config, 1), PHY_OK);
    CHECK_EQ(phy.restarts, 1);
    CHECK_EQ(phy.hop_repeats, 2);
    CHECK_EQ(phy.pll_retries, 0);
    /* A module that is stuck is not asked again. */
    m.hop_stuck = true;
    unsigned repeats = phy.hop_repeats;
    CHECK_EQ(phy_tune(&phy, 6), PHY_TIMEOUT);
    CHECK_EQ(phy.hop_repeats, repeats);
    CHECK_EQ(m.forbidden, 0);
}

/* The sensor alone, without phy_start(): it needs clock, range, power and
 * time, gets them once, and loses its power in phy_stop(). */
static void test_sensor(void)
{
    phy_t phy = {.config = {.io = &IO}};
    reset_model();
    m.hop_resets = 1;
    m.analog[0x69][6] = 0x2a; /* another range; the upper bits stay */
    CHECK_EQ(phy_temperature(&phy), PHY_OK);
    CHECK_EQ(phy.tsens_raw, 0x57);
    CHECK_EQ(m.analog[0x69][6], 0x2f);
    CHECK_EQ(peek(0x60008850u) >> 24 & 1, 0);
    unsigned waited = m.delays;
    CHECK_EQ(phy_temperature(&phy), PHY_OK);
    CHECK_EQ(m.delays, waited); /* already on */
    CHECK_EQ(peek(0x6002600Cu), 0);
    phy_stop(&phy);
    CHECK_EQ(peek(0x60008850u) >> 22 & 7, 0);
    CHECK_EQ(peek(0x60008904u) >> 29 & 1, 0);
    CHECK_EQ(phy_temperature(&phy), PHY_OK); /* and on again */
    CHECK_EQ(phy.tsens_raw, 0x57);

    /* The chip's own offset. Our board has the word 0x1a9. */
    static const struct { uint32_t word; int temperature; } OFFSET[] = {
        {0, 176}, {0x1a9u << 4, 176}, {0x1a9u << 4 | 1, 345}, {0xffffe00du | 0x0a9u << 4, 7},
        {0x100u << 4 | 1, 176}, {0x1ffu << 4 | 2, 431}, {0x0ffu << 4 | 3, -79},
    };
    for (unsigned i = 0; i < sizeof OFFSET / sizeof *OFFSET; i++) {
        *slot(0x6000706Cu) = OFFSET[i].word;
        CHECK_EQ(phy_temperature(&phy), PHY_OK);
        CHECK_EQ(phy.temperature_x10, OFFSET[i].temperature);
        CHECK_EQ(phy.tsens_raw, 0x57);
        CHECK_EQ(*slot(0x6000706Cu), OFFSET[i].word);
    }

    /* Left on in another range by whoever ran before: a reading needs ours. */
    phy_t next = {.config = {.io = &IO}};
    reset_model();
    m.hop_resets = 1;
    *slot(0x60008904u) = 1u << 29;
    *slot(0x60008854u) = 1u << 12;
    *slot(0x60008850u) = 3u << 22;
    m.analog[0x69][6] = 0x27;
    CHECK_EQ(phy_temperature(&next), PHY_OK);
    CHECK_EQ(next.tsens_raw, 0x57);
    CHECK_EQ(m.analog[0x69][6], 0x2f);
    CHECK(!m.range_live);

    /* A range that does not stay gives no reading. */
    phy_t stuck = {.config = {.io = &IO}};
    reset_model();
    m.hop_resets = 1;
    m.range_never = true;
    CHECK_EQ(phy_temperature(&stuck), PHY_TIMEOUT);
    CHECK_EQ(stuck.tsens_raw, 0);
    CHECK_EQ(peek(0x60008850u) >> 22 & 3, 0);

    phy = (phy_t){.config = {.io = &IO}};
    reset_model();
    m.hop_resets = 1;
    m.busy_never = true;
    CHECK_EQ(phy_temperature(&phy), PHY_TIMEOUT);
    CHECK_EQ(phy.tsens_raw, 0);
    CHECK_EQ(peek(0x60008850u) >> 22 & 3, 0); /* next time from the start */
    CHECK_EQ(m.forbidden, 0);
}

/* A start does not depend on what ran before it. */
static void test_known_state(void)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL};
    reset_model();
    m.leftover = true;
    *slot(0x60026014u) = 0xffffffffu; /* as after a chip reset with the clocks opened again */
    CHECK_EQ(phy_start(&phy, &config, 1), PHY_OK);
    CHECK_EQ(phy.pll_retries, 0);
    CHECK_EQ(phy.restarts, 0);
    CHECK_EQ(m.resets_held, 1);
    CHECK_EQ(m.closed_at_release, 1);
    CHECK_EQ(m.hold_late, 0);       /* the hold comes first after the reset */
    CHECK(!m.hold_due);
    CHECK_EQ(m.searches, 4);
    CHECK_EQ(m.owned_searches, 4);  /* software owns the channel in each */
    CHECK_EQ(peek(0x6000E0C4u) >> 25 & 1, 0);
    CHECK_EQ(peek(0x60026018u) & 0x3E1Fu, 0);
    CHECK_EQ(peek(0x60026014u), 0xffffffffu);
    CHECK_EQ(phy_tune(&phy, 6), PHY_OK);
    CHECK_EQ(m.owned_searches, 5);
    m.bad_searches = 3;
    CHECK_EQ(phy_tune(&phy, 1), PHY_NO_LOCK); /* a tune does not restart */
    CHECK_EQ(phy.restarts, 0);

    /* A state that only the missing power clears: once, and counted. */
    reset_model();
    m.blocked = true;
    CHECK_EQ(phy_start(&phy, &config, 1), PHY_OK);
    CHECK_EQ(phy.restarts, 1);
    CHECK_EQ(phy.pll_retries, 2);
    CHECK_EQ(m.power_offs, 1);
    CHECK_EQ(m.loud_starts, 0);
    CHECK_EQ(m.hold_late, 0);
    CHECK_EQ(phy.channel, 1);
    CHECK_EQ(peek(0x60008090u) >> 17 & 1, 0);
    CHECK_EQ(peek(0x60008094u) >> 28 & 1, 0);
    config = phy.config;            /* a caller may pass its own copy back */
    CHECK_EQ(phy_start(&phy, &phy.config, 6), PHY_OK);
    CHECK_EQ(phy.restarts, 0);

    /* No use in repeating these. */
    reset_model();
    CHECK_EQ(phy_start(&phy, &config, 14), PHY_BAD_CHANNEL);
    CHECK_EQ(m.writes, 0);
    reset_model();
    m.hold_never = true;
    CHECK_EQ(phy_start(&phy, &config, 1), PHY_TX_NOT_OFF);
    CHECK_EQ(phy.restarts, 0);
    CHECK_EQ(m.power_offs, 0);
    CHECK_EQ(m.forbidden, 0);
}

/* Nothing may enable the baseband before the transmitter is held and the
 * filters of the MAC are closed, in that order. */
static void test_quiet(void)
{
    phy_t phy;
    phy_config_t config = {&IO, NULL};
    reset_model();
    CHECK(!quiet());
    for (unsigned i = 0; i < 2; i++) { /* a second start without a stop */
        CHECK_EQ(phy_start(&phy, &config, 6), PHY_OK);
        CHECK_EQ(m.baseband_starts, 2 * (i + 1)); /* calibration, receiving */
        CHECK_EQ(m.loud_starts, 0);
        CHECK_EQ(m.hold_late, 0);
        CHECK(!m.hold_due);
        CHECK(!m.filters_first);
        CHECK(quiet());
    }
    CHECK_EQ(phy_tune(&phy, 1), PHY_OK);
    CHECK(quiet());

    unsigned starts = m.baseband_starts;
    CHECK_EQ(phy_mac_reset(&phy), PHY_OK);
    CHECK_EQ(m.baseband_starts, starts + 1);
    CHECK_EQ(m.loud_starts, 0);
    CHECK_EQ(peek(0x60033064u), 0xffffu);
    CHECK_EQ(peek(0x60033024u), 0xffffu);
    CHECK_EQ(peek(0x60026018u) & 4, 0);
    CHECK_EQ(peek(0x6002600Cu) & 0x10000002u, 0x10000002u);
    m.filter_never = true;
    CHECK_EQ(phy_mac_reset(&phy), PHY_TX_NOT_OFF);
    CHECK_EQ(peek(0x6002600Cu) & 2, 0);
    /* A baseband that was off stays off. */
    m.filter_never = false;
    CHECK_EQ(phy_mac_reset(&phy), PHY_OK);
    CHECK_EQ(peek(0x6002600Cu) & 2, 0);

    for (unsigned i = 0; i < 3; i++) {
        reset_model();
        m.hold_never = i == 0;
        m.filter_never = i == 1;
        m.bssid_never = i == 2;
        CHECK_EQ(phy_start(&phy, &config, 6), PHY_TX_NOT_OFF);
        CHECK_EQ(m.baseband_starts, 0);
        CHECK(!phy.started);
    }
}

int main(void)
{
    test_quiet();
    test_sensor();
    test_known_state();
    test_divider();
    test_analog_bus();
    test_start();
    test_ladder();
    test_calibration();
    test_calibration_fails();
    test_never_ready();
    test_tune_mhz();
    test_hop_fill();
    test_pll();
    test_held_current();
    test_hop_repeat();
    CHECK(strcmp(phy_status_name(PHY_NO_LOCK), "no lock") == 0);
    TEST_END();
}
