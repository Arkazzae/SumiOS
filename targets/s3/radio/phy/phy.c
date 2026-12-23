/* ESP32-S3 PHY bring-up for receiving. Each step below is its own
 * function, in the order phy_start runs them. Sources and evidence
 * levels for every register are in ../notes/phy.md, "Our PHY code". */
#include "phy.h"
#include "analog.h"
#include "measured.h"
#include "rxcal.h"
#include <stddef.h>

enum {
    SYSCON_WIFI_CLK_EN = 0x60026014u,
    SYSCON_WIFI_RST_EN = 0x60026018u,
    SYSCON_WIFI_BB_CFG = 0x6002600Cu,
    RTC_DIG_PWC = 0x60008090u,      /* bit 17 Wi-Fi force power-down */
    RTC_DIG_ISO = 0x60008094u,      /* bit 28 Wi-Fi force isolation */
    WIFI_CLOCKS = 0x00FB9FCFu,      /* SYSTEM_WIFI_CLK_EN after ESP-IDF startup */
    MODEM_CLOCKS = 0x0078078Fu,     /* common Wi-Fi and BT clocks */
    CHIP_RESET_OFF = 0x00031FCFu,   /* those of WIFI_CLOCKS a chip reset leaves closed */
    MODEM_RESETS = 0x00003E1Fu,     /* baseband, front end, MAC and all of Bluetooth */
    RESET_US = 10,
    POWER_OFF_US = 5000,
    BB_WIFI_ON = 1u << 1 | 1u << 28,
    BB_ENABLE = 1u << 1,
    MAC_RESET = 1u << 2,            /* in SYSCON_WIFI_RST_EN */
    TX_FORCE = 0x60006110u,         /* bits 11:10 transmitter, 2 forced off */
    TX_FORCE_MASK = 3u << 10,
    TX_FORCE_OFF = 2u << 10,
    TX_STEPS = 0x6000610Cu,         /* bits 2 and 4 open the PA */
    TX_STEPS_PA = 1u << 2 | 1u << 4,
    ADDRESS_MASK = 0x60033064u,     /* + 8i: bit 16 filter i and its ACK */
    BSSID_MASK = 0x60033024u,       /* + 8i: bit 16 BSSID filter i */
    FILTERS = 4,
    FILTER_ON = 1u << 16,
    WIFI_POWER_OFF = 1u << 17,      /* in RTC_DIG_PWC */
    WIFI_ISOLATED = 1u << 28,       /* in RTC_DIG_ISO */
    BBPLL_DONE = 1u << 24,
    NRX_SPUR = 0x6001CC48u,
    BB_TUNED = 0x6001D004u,         /* bit 31 set after the first tune */
    HOP_RESETN = 0x6000E130u,
    HOP_RESETN_BIT = 1u << 17,
    HOP_CHANNEL = 0x6000E0C4u,      /* bits 7:0  2 * (f - 2400) */
    HOP_BYTE_A = 0x6000E14Cu,       /* bits 31:24 per channel */
    HOP_OFFSET = 0x6000E150u,       /* bits 28:20  f - 2144 */
    HOP_WORD = 0x6000E168u,         /* bits 31:24  f - 2400, bits 15:8 per channel */
    HOP_DONE = 0x6000E170u,         /* bits 23:17  f - 2400, set by the module */
    HOP_START = 1u << 8,            /* in HOP_CHANNEL */
    HOP_SOFTWARE = 1u << 25,        /* in HOP_CHANNEL: not the Bluetooth core */
    HOP_SOFTWARE_US = 2,
    HOP_STORE = 1u << 9,            /* in HOP_CHANNEL: HOP_DATA into memory */
    HOP_DATA = 0x6000E148u,
    HOP_WORDS = 3,                  /* memory words per MHz, from 2400 */
    HOP_READ = 0x6000E0C0u,         /* memory word at HOP_CHANNEL bits 7:0 */
    HOP_READ_US = 1,
    HOP_POLL_US = 1,
    HOP_POLLS = 1000,
    HOP_TRIES = 3,
    SENS_TSENS = 0x60008850u,       /* SENS_SAR_TCTRL */
    TSENS_READY = 1u << 8,
    TSENS_POWER = 3u << 22,         /* on, and on by software */
    TSENS_DUMP = 1u << 24,          /* only works with TSENS_POWER set */
    SENS_TSENS2 = 0x60008854u,
    TSENS_XPD = 3u << 12,
    TSENS_XPD_ON = 1u << 12,
    SENS_CLOCKS = 0x60008904u,
    TSENS_CLOCK = 1u << 29,
    SAR_TSENS_DAC = 6,              /* BLOCK_SAR, bits 3:0 */
    TSENS_RANGE = 15,               /* -10 to 80 C, offset 0 */
    TSENS_SETTLE_US = 300,
    EFUSE_BLOCK2 = 0x6000706Cu,     /* EFUSE_RD_SYS_PART1_DATA4: 1:0 version, 12:4 sensor */
    PLL_POLL_US = 20,
    PLL_POLLS = 100,
    PLL_TRIES = 3,
    PLL_MANUAL = 0x80,              /* in reg 2: use the current in bits 3:0 */
    PLL_LOW = 4,                    /* lock flags: cap code below the window */
    PLL_HIGH = 8,                   /* above it */
    PLL_FLAGS = PLL_LOW | PLL_HIGH,
    CAP_MAX = 511,
    CAP_STEPS = 64,
    MIDDLE_MHZ = 2437,              /* the PLL finds its current here */
    QUIET_MHZ = 2484,               /* above channels 1..13, for the DC loop */
};

static const uint32_t HOP_BUSY = 1u << 31; /* in HOP_WORD */

static analog_t bus(const phy_t *phy)
{
    analog_t a = {phy->config.io, phy->config.context, false};
    return a;
}

static uint32_t rd(const phy_t *phy, uint32_t address)
{
    analog_t a = bus(phy);
    return analog_mmio_read(&a, address);
}

static void wr(const phy_t *phy, uint32_t address, uint32_t value)
{
    analog_t a = bus(phy);
    analog_mmio_write(&a, address, value);
}

static void field(const phy_t *phy, uint32_t address, uint32_t mask, uint32_t value)
{
    wr(phy, address, (rd(phy, address) & ~mask) | (value & mask));
}

static void wait_us(const phy_t *phy, unsigned us)
{
    analog_t a = bus(phy);
    analog_delay(&a, us);
}

static bool is_power_field(uint32_t address)
{
    return (address >= 0x60008000u && address < 0x60009000u) ||
           (address >= 0x6000E040u && address < 0x6000E0C0u);
}

static void apply_fields(const phy_t *phy, const phy_field_t *f, unsigned n, bool power)
{
    for (unsigned i = 0; i < n; i++)
        if (is_power_field(f[i].address) == power)
            field(phy, f[i].address, f[i].mask, f[i].value);
}

static void apply_analog(analog_t *a, const phy_analog_t *t, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        analog_write(a, t[i].block, t[i].reg, t[i].value);
}

uint32_t phy_divider(unsigned mhz)
{
    /* f = (n + 32) * 30 MHz with the 40 MHz crystal: n = f / 30 - 32. The
     * shift stays within 32 bits: 2484 << 16 is 0x09b40000. */
    return ((uint32_t)mhz << 16) / 30u - (32u << 16);
}

/* Step 1. Wi-Fi power domain on, then the state a chip reset leaves, whatever
 * ran before: all of the modem in reset with its clocks running, clocks
 * closed, resets released (notes, "A start from a known state"). */
static void step_power_on(const phy_t *phy)
{
    field(phy, SYSCON_WIFI_BB_CFG, BB_ENABLE, 0);
    field(phy, SYSCON_WIFI_CLK_EN, WIFI_CLOCKS, WIFI_CLOCKS);
    field(phy, RTC_DIG_PWC, WIFI_POWER_OFF, 0);
    wait_us(phy, 10);
    field(phy, SYSCON_WIFI_CLK_EN, MODEM_CLOCKS, MODEM_CLOCKS);
    field(phy, SYSCON_WIFI_RST_EN, MODEM_RESETS, MODEM_RESETS);
    wait_us(phy, RESET_US);
    field(phy, SYSCON_WIFI_CLK_EN, CHIP_RESET_OFF, 0);
    field(phy, SYSCON_WIFI_RST_EN, MODEM_RESETS, 0);
    field(phy, RTC_DIG_ISO, WIFI_ISOLATED, 0);
}

/* The transmitter forced off and the PA's steps closed. A reset of the front
 * end or of any part of the Bluetooth core may put both back on automatic. */
static void hold_transmitter(const phy_t *phy)
{
    field(phy, TX_FORCE, TX_FORCE_MASK, TX_FORCE_OFF);
    field(phy, TX_STEPS, TX_STEPS_PA, 0);
}

/* Hold the transmitter off, then close the MAC's filters. The address
 * filters make the hardware acknowledge frames without the CPU. A reset leaves
 * the transmitter on automatic and filter 0 of both banks on, so this comes
 * before the baseband runs, also in a build that only receives. */
static phy_status_t step_quiet(const phy_t *phy)
{
    hold_transmitter(phy);
    if ((rd(phy, TX_FORCE) & TX_FORCE_MASK) != TX_FORCE_OFF || rd(phy, TX_STEPS) & TX_STEPS_PA)
        return PHY_TX_NOT_OFF;
    for (unsigned i = 0; i < 2 * FILTERS; i++) {
        uint32_t filter = (i < FILTERS ? ADDRESS_MASK : BSSID_MASK) + 8 * (i % FILTERS);
        field(phy, filter, FILTER_ON, 0);
        if (rd(phy, filter) & FILTER_ON)
            return PHY_TX_NOT_OFF;
    }
    return PHY_OK;
}

phy_status_t phy_mac_reset(phy_t *phy)
{
    uint32_t on = rd(phy, SYSCON_WIFI_BB_CFG) & BB_ENABLE;
    field(phy, SYSCON_WIFI_BB_CFG, BB_ENABLE, 0);
    field(phy, SYSCON_WIFI_RST_EN, MAC_RESET, MAC_RESET);
    field(phy, SYSCON_WIFI_RST_EN, MAC_RESET, 0);
    phy_status_t s = step_quiet(phy);
    if (s == PHY_OK)
        field(phy, SYSCON_WIFI_BB_CFG, BB_ENABLE, on);
    return s;
}

/* Step 1b. Give the channel to software before the Bluetooth core gets its
 * clock, so that nothing else moves the PLL under a search. Then open the
 * clocks and hold the transmitter before anything else: only now can the front
 * end be written again after its reset. Then reset the analog master's
 * frequency-hop module. At modem power-on it may come up with bits 27 and 29
 * of I2C_ANA+0x154 set and bit 31 of +0x0c4 clear. The modem reset pulse does
 * not clear that state, CPU writes to those bits do not land, and the AGC and
 * baseband stay deaf (notes, "Device results"). Its reset is active low:
 * I2C_ANA+0x130 bit 17. */
static void step_hop_reset(const phy_t *phy)
{
    field(phy, HOP_CHANNEL, HOP_SOFTWARE, HOP_SOFTWARE);
    field(phy, SYSCON_WIFI_CLK_EN, WIFI_CLOCKS, WIFI_CLOCKS);
    hold_transmitter(phy);
    field(phy, HOP_RESETN, HOP_RESETN_BIT, 0);
    wait_us(phy, 1);
    field(phy, HOP_RESETN, HOP_RESETN_BIT, HOP_RESETN_BIT);
    field(phy, HOP_CHANNEL, HOP_SOFTWARE, HOP_SOFTWARE); /* in case the reset cleared it */
}

/* Step 2. Power, temperature-sensor and analog-master fields, then wait
 * until the BBPLL reports its calibration done. */
static phy_status_t step_bbpll_lock(const phy_t *phy)
{
    apply_fields(phy, PHY_DIGITAL_INIT, PHY_DIGITAL_INIT_COUNT, true);
    for (unsigned i = 0; i < PHY_SPIN; i++)
        if (rd(phy, ANALOG_CONF0) & BBPLL_DONE)
            return PHY_OK;
    return PHY_TIMEOUT;
}

/* Step 3. Static analog state: bias, BBPLL, RF top, RF PLL and the RX
 * front end. The bias trim and the RX front end are written with their
 * measured values and read back; the closed loops that would find them
 * on another board are still open (notes, "Steps still open"). */
static phy_status_t step_analog_static(const phy_t *phy)
{
    analog_t a = bus(phy);
    apply_analog(&a, PHY_ANALOG_INIT, PHY_ANALOG_INIT_COUNT);
    apply_analog(&a, PHY_ANALOG_RXFE, PHY_ANALOG_RXFE_COUNT);
    if (a.timed_out)
        return PHY_TIMEOUT;
    for (unsigned i = 0; i < PHY_ANALOG_RXFE_COUNT; i++)
        if (analog_read(&a, PHY_ANALOG_RXFE[i].block, PHY_ANALOG_RXFE[i].reg) !=
            PHY_ANALOG_RXFE[i].value)
            return PHY_TIMEOUT;
    return a.timed_out ? PHY_TIMEOUT : PHY_OK;
}

/* Step 4. Static digital state: front end, AGC, 11b and NRX receivers,
 * BT baseband words the receive path shares, frequency-hop memory. */
static void step_digital_static(const phy_t *phy)
{
    apply_fields(phy, PHY_DIGITAL_INIT, PHY_DIGITAL_INIT_COUNT, false);
}

/* RF PLL: divider into the sigma-delta modulator, then the PLL's own
 * band search. Returns the cap code it chose (nine bits), or -1. */
static int pll_band_search(analog_t *a, const phy_t *phy, unsigned mhz)
{
    uint32_t n = phy_divider(mhz);
    analog_write_bits(a, BLOCK_RFPLL, 0x0b, 6, 6, 0);
    analog_write(a, BLOCK_SDM, 0, 0x07);
    analog_write(a, BLOCK_SDM, 3, (uint8_t)(n >> 16));
    analog_write(a, BLOCK_SDM, 4, (uint8_t)(n >> 8));
    analog_write(a, BLOCK_SDM, 5, (uint8_t)n);
    analog_write(a, BLOCK_SDM, 0, 0x17);
    analog_write_bits(a, BLOCK_RFPLL, 0, 6, 6, 1);
    analog_write_bits(a, BLOCK_RFPLL, 0, 5, 5, 0);
    analog_write_bits(a, BLOCK_RFPLL, 0, 5, 5, 1);
    analog_write_bits(a, BLOCK_RFPLL, 0, 6, 6, 0);
    uint8_t state = 0;
    for (unsigned i = 0; i < PLL_POLLS && !(state & 2) && !a->timed_out; i++) {
        wait_us(phy, PLL_POLL_US);
        state = analog_read(a, BLOCK_RFPLL, 7);
    }
    if (!(state & 2) || a->timed_out)
        return -1;
    int cap = analog_read(a, BLOCK_RFPLL, 5) | (state & 4) << 6;
    analog_write_bits(a, BLOCK_RFPLL, 0x0b, 6, 6, 1);
    return cap;
}

/* Lock-detector flags for one cap code. */
static uint8_t cap_flags(analog_t *a, const phy_t *phy, int cap)
{
    analog_write(a, BLOCK_RFPLL, 1, (uint8_t)cap);
    analog_write_bits(a, BLOCK_RFPLL, 2, 4, 4, (uint8_t)(cap >> 8));
    wait_us(phy, PLL_POLL_US);
    return analog_read(a, BLOCK_RFPLL, 0x0c) & PLL_FLAGS;
}

/* First code from `cap` on, in steps of `step`, whose flags are `want`,
 * or -1. Flags that are neither `want` nor `pass` end the walk. */
static int cap_walk(analog_t *a, const phy_t *phy, int cap, int step, uint8_t pass, uint8_t want)
{
    for (int k = 0; k <= CAP_STEPS && cap >= 0 && cap <= CAP_MAX && !a->timed_out; k++, cap += step) {
        uint8_t f = cap_flags(a, phy, cap);
        if (f == want)
            return cap;
        if (f != pass)
            return -1;
    }
    return -1;
}

typedef struct {
    int low, middle, high;
} pll_window_t;

/* One try: band search, both edges of the lock window around its code, and
 * the middle, which must be free of flags. The search may end just outside
 * the window. */
static phy_status_t pll_try(const phy_t *phy, analog_t *a, unsigned mhz, pll_window_t *w)
{
    int start = pll_band_search(a, phy, mhz);
    if (start < 0)
        return a->timed_out ? PHY_TIMEOUT : PHY_NO_LOCK;
    uint8_t f = cap_flags(a, phy, start);
    if (f)
        start = cap_walk(a, phy, start, f == PLL_LOW ? 1 : -1, f, 0);
    w->low = start < 0 ? -1 : cap_walk(a, phy, start, -1, 0, PLL_LOW);
    w->high = w->low < 0 ? -1 : cap_walk(a, phy, start, 1, 0, PLL_HIGH);
    w->middle = (w->low + w->high) / 2;
    f = w->high < 0 ? PLL_FLAGS : cap_flags(a, phy, w->middle);
    return a->timed_out ? PHY_TIMEOUT : f ? PHY_NO_LOCK : PHY_OK;
}

/* Reg 2 as it must stand for a cap code. */
static uint8_t pll_mode(const phy_t *phy, unsigned cap)
{
    return (uint8_t)(PLL_MANUAL | (cap >> 8 & 1) << 4 | phy->pll_current);
}

/* A failed search is repeated with the same current, and counted for the
 * caller to see. A hop start may have left another current, and so may
 * whatever broke the try before, so it is written each time. */
static phy_status_t pll_window(phy_t *phy, analog_t *a, unsigned mhz, pll_window_t *w)
{
    for (unsigned i = 0;; i++) {
        analog_write(a, BLOCK_RFPLL, 2, pll_mode(phy, 0));
        phy_status_t s = pll_try(phy, a, mhz, w);
        if (s != PHY_NO_LOCK || i == PLL_TRIES - 1)
            return s;
        phy->pll_retries++;
    }
}

/* The PLL finds its own current while reg 2 bit 7 is clear, and may change
 * its choice with the temperature. Take it once per start, as soon as the
 * search is done, and look for no window before it is held: the window moves
 * with it. Every current has one (notes), so the choice needs no proof. */
static phy_status_t pll_find_current(phy_t *phy, analog_t *a)
{
    for (unsigned i = 0;; i++) {
        analog_write_bits(a, BLOCK_RFPLL, 2, 7, 7, 0);
        int cap = pll_band_search(a, phy, MIDDLE_MHZ);
        uint8_t current = analog_read(a, BLOCK_RFPLL, 6) & 15;
        if (a->timed_out)
            return PHY_TIMEOUT;
        if (cap >= 0) {
            phy->pll_current = current;
            phy->pll_fixed = true;
            return PHY_OK;
        }
        if (i == PLL_TRIES - 1)
            return PHY_NO_LOCK;
        phy->pll_retries++;
    }
}

/* Step 6. RF PLL: its current once, then the middle of the lock window with
 * that current. */
static phy_status_t step_pll(phy_t *phy, unsigned channel, unsigned mhz)
{
    analog_t a = bus(phy);
    phy_status_t s = phy->pll_fixed ? PHY_OK : pll_find_current(phy, &a);
    pll_window_t w = {0};
    if (s == PHY_OK)
        s = pll_window(phy, &a, mhz, &w);
    if (s != PHY_OK)
        return s;
    phy->cap[channel] = (uint16_t)w.middle;
    phy->cap_low[channel] = (uint16_t)w.low;
    phy->cap_high[channel] = (uint16_t)w.high;
    return PHY_OK;
}

/* The hop module writes the PLL from its own memory when it starts: cap,
 * mode and divider of the frequency. The first word's third byte is a
 * Bluetooth transmit power correction: none. */
static uint32_t hop_word(const phy_t *phy, unsigned mhz, unsigned cap, unsigned i)
{
    return i == 0 ? (uint32_t)pll_mode(phy, cap) << 8 | (cap & 0xff) : i == 1 ? phy_divider(mhz) : 0;
}

static void step_hop_memory(const phy_t *phy, unsigned mhz, unsigned cap)
{
    for (unsigned i = 0; i < HOP_WORDS; i++) {
        field(phy, HOP_CHANNEL, 0xffu, HOP_WORDS * (mhz - 2400) + i);
        wr(phy, HOP_DATA, hop_word(phy, mhz, cap, i));
        field(phy, HOP_CHANNEL, HOP_STORE, HOP_STORE);
        field(phy, HOP_CHANNEL, HOP_STORE, 0);
    }
}

/* The module loads this entry without the CPU, so nothing else would notice
 * one that did not land. */
static bool hop_memory_holds(const phy_t *phy, unsigned mhz, unsigned cap)
{
    for (unsigned i = 0; i < HOP_WORDS; i++) {
        field(phy, HOP_CHANNEL, 0xffu, HOP_WORDS * (mhz - 2400) + i);
        wait_us(phy, HOP_READ_US);
        if (rd(phy, HOP_READ) != hop_word(phy, mhz, cap, i))
            return false;
    }
    return true;
}

/* Step 8c. After the hop start the PLL must hold our values and be locked. */
static phy_status_t step_pll_check(const phy_t *phy, unsigned mhz, unsigned cap)
{
    analog_t a = bus(phy);
    uint32_t n = phy_divider(mhz);
    wait_us(phy, PLL_POLL_US);
    bool good = analog_read(&a, BLOCK_RFPLL, 1) == (cap & 0xff) &&
                analog_read(&a, BLOCK_RFPLL, 2) == pll_mode(phy, cap) &&
                analog_read(&a, BLOCK_SDM, 3) == (uint8_t)(n >> 16) &&
                analog_read(&a, BLOCK_SDM, 4) == (uint8_t)(n >> 8) &&
                analog_read(&a, BLOCK_SDM, 5) == (uint8_t)n &&
                !(analog_read(&a, BLOCK_RFPLL, 0x0c) & PLL_FLAGS);
    return a.timed_out ? PHY_TIMEOUT : good ? PHY_OK : PHY_NO_LOCK;
}

/* Step 5. Receive calibration: filter trims, then the DC codes on a quiet
 * frequency, then the gain memory. No transmit path, no tone. */
static phy_status_t step_rx_calibration(phy_t *phy)
{
    analog_t a = bus(phy);
    phy_status_t s = rxcal_filters(&a);
    if (s == PHY_OK)
        s = step_pll(phy, 0, QUIET_MHZ);
    if (s == PHY_OK)
        s = rxcal_dc(phy, &a);
    if (s == PHY_OK)
        rxcal_gain_memory(phy, &a);
    return s;
}

/* The frequency in the hop module's words. */
static void step_hop_words(const phy_t *phy, unsigned mhz)
{
    uint32_t d = mhz - 2400;
    field(phy, HOP_CHANNEL, 0xffu, 2 * d);
    field(phy, HOP_OFFSET, 0x1ff40000u, (mhz - 2144) << 20);
    field(phy, HOP_WORD, 0xff000000u, d << 24);
}

/* Step 7. Per-channel digital words: hop module and the spur filter. */
static phy_status_t step_channel_words(const phy_t *phy, unsigned channel, unsigned mhz)
{
    step_hop_words(phy, mhz);
    field(phy, BB_TUNED, 1u << 31, 1u << 31);
    for (unsigned i = 0; i < PHY_CHANNEL_WORD_COUNT; i++) {
        const phy_channel_word_t *w = &PHY_CHANNEL_WORDS[i];
        if (w->channel != channel)
            continue;
        wr(phy, NRX_SPUR, w->spur);
        field(phy, HOP_BYTE_A, 0xff000000u, (uint32_t)w->hop_byte << 24);
        field(phy, HOP_WORD, 0x0000ff00u, (uint32_t)w->hop_byte << 8);
        return PHY_OK;
    }
    return PHY_UNMEASURED;
}

/* Clock, range and power of the temperature sensor, then the time it needs
 * to settle. It then stays on until phy_stop(). Its registers outlive a
 * reset of the CPU, so power alone does not say that the range is ours. */
static phy_status_t sensor_on(phy_t *phy)
{
    if (phy->sensor_set && (rd(phy, SENS_TSENS) & TSENS_POWER) == TSENS_POWER)
        return PHY_OK;
    phy->sensor_set = false;
    analog_t a = bus(phy);
    field(phy, SENS_TSENS, TSENS_POWER, 0);
    field(phy, SENS_CLOCKS, TSENS_CLOCK, TSENS_CLOCK);
    analog_write_bits(&a, BLOCK_SAR, SAR_TSENS_DAC, 3, 0, TSENS_RANGE);
    unsigned range = analog_read(&a, BLOCK_SAR, SAR_TSENS_DAC) & 15u;
    if (a.timed_out || range != TSENS_RANGE)
        return PHY_TIMEOUT;
    field(phy, SENS_TSENS2, TSENS_XPD, TSENS_XPD_ON);
    field(phy, SENS_TSENS, TSENS_POWER, TSENS_POWER);
    wait_us(phy, TSENS_SETTLE_US);
    phy->sensor_set = true;
    return PHY_OK;
}

/* What this chip's sensor reads too much, in 0.1 degrees C: eight bits and a
 * sign, written at the factory. Block version 0 has none. */
static int sensor_offset(const phy_t *phy)
{
    uint32_t v = rd(phy, EFUSE_BLOCK2);
    int size = (int)(v >> 4 & 0xffu);
    return !(v & 3u) ? 0 : v >> 12 & 1u ? -size : size;
}

phy_status_t phy_temperature(phy_t *phy)
{
    /* SENS_SAR_TCTRL: request a reading, wait for ready, read bits 7:0.
     * With offset 0: T = 0.4386 * raw - 20.52 degrees C, less the chip's own. */
    phy->tsens_raw = 0;
    phy_status_t s = sensor_on(phy);
    if (s != PHY_OK)
        return s;
    field(phy, SENS_TSENS, TSENS_DUMP, TSENS_DUMP);
    uint32_t v = 0;
    bool ready = false;
    for (unsigned i = 0; i < PHY_SPIN && !ready; i++) {
        v = rd(phy, SENS_TSENS);
        ready = v & TSENS_READY;
    }
    field(phy, SENS_TSENS, TSENS_DUMP, 0);
    if (!ready)
        return PHY_TIMEOUT;
    phy->tsens_raw = (uint8_t)v;
    int t = ((int32_t)phy->tsens_raw * 4386 - 205200) / 1000;
    phy->temperature_x10 = (int16_t)(t - sensor_offset(phy));
    return PHY_OK;
}

static bool hop_idle(const phy_t *phy)
{
    for (unsigned i = 0; i < HOP_POLLS; i++) {
        if (!(rd(phy, HOP_WORD) & HOP_BUSY))
            return true;
        wait_us(phy, HOP_POLL_US);
    }
    return false;
}

/* Step 8b. Start the frequency-hop module on the channel words: pulse
 * 0x0c4 bit 8, wait while 0x168 bit 31 is set, then read the channel
 * it reached from 0x170 bits 23:17. Up to three tries. [static] */
static phy_status_t step_hop_start(const phy_t *phy, unsigned mhz)
{
    uint32_t d = mhz - 2400;
    for (unsigned t = 0; t < HOP_TRIES; t++) {
        if (!hop_idle(phy))
            return PHY_TIMEOUT;
        field(phy, HOP_CHANNEL, HOP_START, HOP_START);
        field(phy, HOP_CHANNEL, HOP_START, 0);
        wait_us(phy, 1);
        if (!hop_idle(phy))
            return PHY_TIMEOUT;
        if ((rd(phy, HOP_DONE) >> 17 & 0x7fu) == d)
            return PHY_OK;
    }
    return PHY_NO_HOP;
}

/* Steps 8b and 8c, with software as the owner of the channel. One start whose
 * PLL does not stand is repeated, and counted. */
static phy_status_t step_hop(phy_t *phy, unsigned mhz, unsigned cap)
{
    phy_status_t s = PHY_OK;
    for (unsigned i = 0; i < 2; i++) {
        phy->hop_repeats += i;
        s = step_hop_start(phy, mhz);
        if (s == PHY_OK)
            s = step_pll_check(phy, mhz, cap);
        if (s != PHY_NO_LOCK)
            break;
    }
    return s;
}

phy_status_t phy_tune(phy_t *phy, unsigned channel)
{
    if (channel < 1 || channel > PHY_CHANNELS)
        return PHY_BAD_CHANNEL;
    /* The Bluetooth core gets the channel back only when the PLL stands. */
    field(phy, HOP_CHANNEL, HOP_SOFTWARE, HOP_SOFTWARE);
    wait_us(phy, HOP_SOFTWARE_US);
    phy->channel = 0;
    phy->tx = NULL; /* any vouched power was for the channel before */
    unsigned mhz = 2407 + 5 * channel;
    phy_status_t s = step_pll(phy, channel, mhz);
    if (s != PHY_OK)
        return s;
    step_hop_memory(phy, mhz, phy->cap[channel]);
    phy_status_t w = step_channel_words(phy, channel, mhz);
    s = step_hop(phy, mhz, phy->cap[channel]);
    if (s != PHY_OK)
        return s;
    field(phy, HOP_CHANNEL, HOP_SOFTWARE, 0);
    phy->channel = channel;
    return w;
}

phy_status_t phy_tune_mhz(phy_t *phy, unsigned mhz)
{
    if (mhz < PHY_MHZ_LOW || mhz > PHY_MHZ_HIGH)
        return PHY_BAD_CHANNEL;
    phy->channel = 0;
    phy->tx = NULL;
    /* Before the PLL moves, so that the Bluetooth core cannot move it too. */
    field(phy, HOP_CHANNEL, HOP_SOFTWARE, HOP_SOFTWARE);
    wait_us(phy, HOP_SOFTWARE_US);
    phy_status_t s = step_pll(phy, 0, mhz);
    if (s != PHY_OK)
        return s;
    step_hop_memory(phy, mhz, phy->cap[0]);
    step_hop_words(phy, mhz);
    return step_hop(phy, mhz, phy->cap[0]);
}

phy_status_t phy_hop_fill(phy_t *phy, unsigned first, unsigned last, unsigned step)
{
    if (first < PHY_HOP_LOW || last > PHY_HOP_HIGH || first > last || step - 1 >= PHY_HOP_HIGH)
        return PHY_BAD_CHANNEL;
    phy->channel = 0;
    phy->tx = NULL;
    field(phy, HOP_CHANNEL, HOP_SOFTWARE, HOP_SOFTWARE);
    wait_us(phy, HOP_SOFTWARE_US);
    for (unsigned mhz = first; mhz <= last; mhz += step) {
        phy_status_t s = step_pll(phy, 0, mhz);
        if (s != PHY_OK)
            return s;
        step_hop_memory(phy, mhz, phy->cap[0]);
        if (!hop_memory_holds(phy, mhz, phy->cap[0]))
            return PHY_NO_HOP;
    }
    field(phy, HOP_CHANNEL, HOP_SOFTWARE, 0);
    return PHY_OK;
}

static phy_status_t start_once(phy_t *phy, unsigned channel)
{
    step_power_on(phy);
    step_hop_reset(phy);
    phy_status_t s = step_bbpll_lock(phy);
    if (s == PHY_OK)
        s = step_analog_static(phy);
    if (s != PHY_OK)
        return s;
    /* Lock the RF PLL on the start channel before the digital state is
     * written, as the library does: its PLL calibration comes before the
     * AGC and baseband init (B2 step snapshots). */
    s = step_pll(phy, channel, 2407 + 5 * channel);
    if (s != PHY_OK)
        return s;
    /* The receive calibration already enables the baseband. */
    s = step_quiet(phy);
    if (s != PHY_OK)
        return s;
    step_digital_static(phy);
    s = step_rx_calibration(phy);
    if (s != PHY_OK)
        return s;
    phy_temperature(phy);
    s = phy_tune(phy, channel);
    if (s != PHY_OK && s != PHY_UNMEASURED)
        return s;
    field(phy, SYSCON_WIFI_BB_CFG, BB_WIFI_ON, BB_WIFI_ON);
    phy->started = true;
    return s;
}

void phy_stop(phy_t *phy)
{
    analog_t a = bus(phy);
    field(phy, SYSCON_WIFI_BB_CFG, 1u << 1, 0);
    field(phy, SENS_TSENS, TSENS_POWER, 0);
    apply_analog(&a, PHY_ANALOG_CLOSE, PHY_ANALOG_CLOSE_COUNT);
    for (unsigned i = 0; i < PHY_DIGITAL_CLOSE_COUNT; i++)
        field(phy, PHY_DIGITAL_CLOSE[i].address, PHY_DIGITAL_CLOSE[i].mask,
              PHY_DIGITAL_CLOSE[i].value);
    phy->started = false;
    phy->channel = 0;
}

phy_status_t phy_start(phy_t *phy, const phy_config_t *config, unsigned channel)
{
    const phy_config_t c = *config;
    *phy = (phy_t){.config = c};
    if (channel < 1 || channel > PHY_CHANNELS)
        return PHY_BAD_CHANNEL;
    phy_status_t s = start_once(phy, channel);
    /* The same searches again would meet the same state. Once, take the power
     * from the modem and its analog part. A transmitter that cannot be held off
     * is no such case. */
    if (s == PHY_TIMEOUT || s == PHY_NO_LOCK || s == PHY_NO_HOP || s == PHY_CAL_FAILED) {
        unsigned retries = phy->pll_retries, repeats = phy->hop_repeats;
        phy_stop(phy);
        field(phy, RTC_DIG_ISO, WIFI_ISOLATED, WIFI_ISOLATED);
        field(phy, RTC_DIG_PWC, WIFI_POWER_OFF, WIFI_POWER_OFF);
        wait_us(phy, POWER_OFF_US);
        *phy = (phy_t){.config = c, .pll_retries = retries, .hop_repeats = repeats, .restarts = 1};
        s = start_once(phy, channel);
    }
    return s;
}

const char *phy_status_name(phy_status_t status)
{
    switch (status) {
    case PHY_OK: return "ok";
    case PHY_TIMEOUT: return "timeout";
    case PHY_NO_LOCK: return "no lock";
    case PHY_BAD_CHANNEL: return "bad channel";
    case PHY_UNMEASURED: return "unmeasured channel";
    case PHY_NO_HOP: return "hop failed";
    case PHY_CAL_FAILED: return "calibration failed";
    case PHY_TX_NOT_OFF: return "TX lines not off";
    case PHY_TX_REFUSED: return "transmit refused";
    }
    return "?";
}
