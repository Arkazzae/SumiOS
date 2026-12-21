/* ESP32-S3 PHY bring-up for receiving. Each step below is its own
 * function, in the order phy_start runs them. Sources and evidence
 * levels for every register are in ../notes/phy.md, "Our PHY code". */
#include "phy.h"
#include "analog.h"
#include "measured.h"
#include <stddef.h>

enum {
    SYSCON_WIFI_CLK_EN = 0x60026014u,
    SYSCON_WIFI_RST_EN = 0x60026018u,
    SYSCON_WIFI_BB_CFG = 0x6002600Cu,
    RTC_DIG_PWC = 0x60008090u,      /* bit 17 Wi-Fi force power-down */
    RTC_DIG_ISO = 0x60008094u,      /* bit 28 Wi-Fi force isolation */
    WIFI_CLOCKS = 0x00FB9FCFu,      /* SYSTEM_WIFI_CLK_EN after ESP-IDF startup */
    MODEM_CLOCKS = 0x0078078Fu,     /* common Wi-Fi and BT clocks */
    MODEM_RESETS = 0x00002A1Fu,     /* pulsed at power-up */
    CORE_RESETS = 0x00003E0Cu,      /* MAC and BT resets released after */
    BB_WIFI_ON = 1u << 1 | 1u << 28,
    BBPLL_DONE = 1u << 24,
    FE = 0x60006000u,
    FE_IQ = FE + 0x07C,
    FE_RX_COMP = FE + 0x014,
    FE_GAIN_ADDR = FE + 0x0C8,
    FE_GAIN_DATA = FE + 0x0CC,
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
    HOP_POLL_US = 1,
    HOP_POLLS = 1000,
    HOP_TRIES = 3,
    SENS_TSENS = 0x60008850u,       /* SENS_SAR_TCTRL */
    TSENS_READY = 1u << 8,
    TSENS_DUMP = 1u << 24,
    PLL_POLL_US = 20,
    PLL_POLLS = 100,
    CAP_STEPS = 64,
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
    /* f = (n + 32) * 30 MHz with the 40 MHz crystal: n = f / 30 - 32. */
    return (uint32_t)(((uint64_t)mhz << 16) / 30u) - (32u << 16);
}

/* Step 1. Wi-Fi power domain on, clocks on, modem resets pulsed. */
static void step_power_on(const phy_t *phy)
{
    field(phy, SYSCON_WIFI_CLK_EN, WIFI_CLOCKS, WIFI_CLOCKS);
    field(phy, RTC_DIG_PWC, 1u << 17, 0);
    wait_us(phy, 10);
    field(phy, SYSCON_WIFI_CLK_EN, MODEM_CLOCKS, MODEM_CLOCKS);
    field(phy, SYSCON_WIFI_RST_EN, MODEM_RESETS, MODEM_RESETS);
    field(phy, SYSCON_WIFI_RST_EN, MODEM_RESETS, 0);
    field(phy, RTC_DIG_ISO, 1u << 28, 0);
    field(phy, SYSCON_WIFI_RST_EN, CORE_RESETS, 0);
}

/* Step 1b. Reset the analog master's frequency-hop module. At modem
 * power-on it may come up with bits 27 and 29 of I2C_ANA+0x154 set and
 * bit 31 of +0x0c4 clear. The modem reset pulse does not clear that
 * state, CPU writes to those bits do not land, and the AGC and baseband
 * stay deaf (notes, "Device results"). Its reset is active low:
 * I2C_ANA+0x130 bit 17. */
static void step_hop_reset(const phy_t *phy)
{
    field(phy, HOP_RESETN, HOP_RESETN_BIT, 0);
    wait_us(phy, 1);
    field(phy, HOP_RESETN, HOP_RESETN_BIT, HOP_RESETN_BIT);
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

static void gain_write(const phy_t *phy, const phy_gain_t *g, unsigned n)
{
    /* Gain memory port: word 1 then word 0 per index. */
    for (unsigned i = 0; i < n; i++) {
        uint32_t index = (uint32_t)g[i].index << 8;
        wr(phy, FE_GAIN_DATA, g[i].high);
        wr(phy, FE_GAIN_ADDR, index + 0x100F0u);
        wr(phy, FE_GAIN_DATA, g[i].low);
        wr(phy, FE_GAIN_ADDR, index + 0x1000Fu);
    }
    field(phy, FE_GAIN_ADDR, 1u << 16, 0);
}

/* Step 5. RX gain table with the RX DC codes per gain step, RX IQ and
 * the RF-top trims. Only from captured values for now. */
static phy_status_t step_rx_calibration(const phy_t *phy)
{
    const phy_rx_cal_t *c = phy->config.rx_cal;
    if (!c)
        return PHY_NOT_CALIBRATED;
    gain_write(phy, c->gain, c->gain_count);
    wr(phy, FE_IQ, c->iq);
    for (unsigned i = 0; i < 8; i++)
        wr(phy, FE_RX_COMP + 4 * i, c->rx_comp[i]);
    static const uint8_t TOP[8] = {0x14, 0x15, 0x16, 0x17, 0x1c, 0x1d, 0x1e, 0x1f};
    analog_t a = bus(phy);
    for (unsigned i = 0; i < 8; i++)
        analog_write(&a, BLOCK_TOP, TOP[i], c->top_trim[i]);
    return a.timed_out ? PHY_TIMEOUT : PHY_OK;
}

/* RF PLL: divider into the sigma-delta modulator, then the PLL's own
 * band search. Returns the cap code it chose, or -1. */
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
    bool done = false;
    for (unsigned i = 0; i < PLL_POLLS && !done && !a->timed_out; i++) {
        wait_us(phy, PLL_POLL_US);
        done = analog_read(a, BLOCK_RFPLL, 7) & 2;
    }
    if (!done || a->timed_out)
        return -1;
    int cap = analog_read(a, BLOCK_RFPLL, 5);
    analog_write_bits(a, BLOCK_RFPLL, 0x0b, 6, 6, 1);
    return cap;
}

/* Lock-detector flags for one cap code: bit 2 below the window, bit 3
 * above it. */
static uint8_t cap_flags(analog_t *a, const phy_t *phy, int cap)
{
    analog_write(a, BLOCK_RFPLL, 1, (uint8_t)cap);
    analog_write_bits(a, BLOCK_RFPLL, 2, 4, 4, 0);
    wait_us(phy, PLL_POLL_US);
    return analog_read(a, BLOCK_RFPLL, 0x0c) & 0x0c;
}

/* Step 6. RF PLL band search and lock window. From the band search's
 * code, walk down to the first code flagged low and up to the first code
 * flagged high, then settle in the middle. */
static phy_status_t step_pll(phy_t *phy, unsigned channel, unsigned mhz)
{
    analog_t a = bus(phy);
    int start = pll_band_search(&a, phy, mhz);
    if (start < 0)
        return a.timed_out ? PHY_TIMEOUT : PHY_NO_LOCK;
    int low = -1, high = -1;
    for (int c = start, k = 0; c >= 0 && k < CAP_STEPS && !a.timed_out; c--, k++)
        if (cap_flags(&a, phy, c) & 4) {
            low = c;
            break;
        }
    for (int c = start + 1, k = 0; c <= 255 && k < CAP_STEPS && !a.timed_out; c++, k++)
        if (cap_flags(&a, phy, c) & 8) {
            high = c;
            break;
        }
    if (a.timed_out)
        return PHY_TIMEOUT;
    if (low < 0 || high < 0)
        return PHY_NO_LOCK;
    int cap = (low + high) / 2;
    analog_write(&a, BLOCK_RFPLL, 1, (uint8_t)cap);
    analog_write_bits(&a, BLOCK_RFPLL, 2, 4, 4, 0);
    /* Copy the PLL's current setting (reg 6, bits 2:0) into reg 2, then
     * close the loop with reg 2 bit 7. */
    uint8_t current = analog_read(&a, BLOCK_RFPLL, 6) & 7;
    analog_write_bits(&a, BLOCK_RFPLL, 2, 2, 0, current);
    analog_write_bits(&a, BLOCK_RFPLL, 2, 7, 7, 1);
    phy->cap[channel] = (uint8_t)cap;
    phy->cap_low[channel] = (uint8_t)low;
    phy->cap_high[channel] = (uint8_t)high;
    return a.timed_out ? PHY_TIMEOUT : PHY_OK;
}

/* Step 7. Per-channel digital words: frequency-hop memory, the spur
 * filter and the per-channel part of the receive calibration. */
static phy_status_t step_channel_words(const phy_t *phy, unsigned channel, unsigned mhz)
{
    uint32_t d = mhz - 2400;
    field(phy, HOP_CHANNEL, 0xffu, 2 * d);
    field(phy, HOP_OFFSET, 0x1ff40000u, (mhz - 2144) << 20);
    field(phy, HOP_WORD, 0xff000000u, d << 24);
    field(phy, BB_TUNED, 1u << 31, 1u << 31);
    const phy_rx_cal_t *c = phy->config.rx_cal;
    if (c && c->channel_gain[channel])
        gain_write(phy, c->channel_gain[channel], c->channel_gain_count[channel]);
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

phy_status_t phy_temperature(phy_t *phy)
{
    /* SENS_SAR_TCTRL: request a reading, wait for ready, read bits 7:0.
     * DAC setting 15 (offset 0) as left by the static analog state:
     * T = 0.4386 * raw - 20.52 degrees C. */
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
    phy->temperature_x10 = (int16_t)(((int32_t)phy->tsens_raw * 4386 - 205200) / 1000);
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

phy_status_t phy_tune(phy_t *phy, unsigned channel)
{
    if (channel < 1 || channel > PHY_CHANNELS)
        return PHY_BAD_CHANNEL;
    unsigned mhz = 2407 + 5 * channel;
    phy_status_t s = step_pll(phy, channel, mhz);
    if (s != PHY_OK)
        return s;
    phy->channel = channel;
    phy_status_t w = step_channel_words(phy, channel, mhz);
    s = step_hop_start(phy, mhz);
    return s != PHY_OK ? s : w;
}

phy_status_t phy_start(phy_t *phy, const phy_config_t *config, unsigned channel)
{
    *phy = (phy_t){.config = *config};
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
    if (channel < 1 || channel > PHY_CHANNELS)
        return PHY_BAD_CHANNEL;
    s = step_pll(phy, channel, 2407 + 5 * channel);
    if (s != PHY_OK)
        return s;
    step_digital_static(phy);
    phy_status_t cal = step_rx_calibration(phy);
    if (cal == PHY_TIMEOUT)
        return cal;
    phy_temperature(phy);
    s = phy_tune(phy, channel);
    if (s != PHY_OK && s != PHY_UNMEASURED)
        return s;
    field(phy, SYSCON_WIFI_BB_CFG, BB_WIFI_ON, BB_WIFI_ON);
    phy->started = true;
    return cal != PHY_OK ? cal : s;
}

void phy_stop(phy_t *phy)
{
    analog_t a = bus(phy);
    field(phy, SYSCON_WIFI_BB_CFG, 1u << 1, 0);
    apply_analog(&a, PHY_ANALOG_CLOSE, PHY_ANALOG_CLOSE_COUNT);
    for (unsigned i = 0; i < PHY_DIGITAL_CLOSE_COUNT; i++)
        field(phy, PHY_DIGITAL_CLOSE[i].address, PHY_DIGITAL_CLOSE[i].mask,
              PHY_DIGITAL_CLOSE[i].value);
    phy->started = false;
    phy->channel = 0;
}

const char *phy_status_name(phy_status_t status)
{
    switch (status) {
    case PHY_OK: return "ok";
    case PHY_TIMEOUT: return "timeout";
    case PHY_NO_LOCK: return "no lock";
    case PHY_BAD_CHANNEL: return "bad channel";
    case PHY_UNMEASURED: return "unmeasured channel";
    case PHY_NOT_CALIBRATED: return "not calibrated";
    case PHY_NO_HOP: return "hop failed";
    }
    return "?";
}
