/* Transmit path set-up. Sources and evidence levels are in
 * ../notes/phy.md, "Transmit path".
 *
 * Frames are sent by hardware: the MAC starts a sequencer, which plays
 * short programs onto the power lines (pbus). So the set-up never drives a
 * transmit line itself. Only phy_tx_off() commands one, and only to zero. */
#include "txpower.h"
#if PHY_TRANSMIT
_Static_assert(PHY_TX_PA >= 0 && PHY_TX_PA <= 0x7F, "a PA code has seven bits");
#include "analog.h"
#include <stddef.h>

enum {
    FE = 0x60006000u,
    FE_BASE = FE + 0x000,         /* 25:18 gain memory index of the first TX entry */
    TX_BASE = 0xA0,
    TONE = FE + 0x040,            /* bit 18: test tone on */
    TONE_ON = 1u << 18,
    TX_ENTRIES = 32,              /* 16 for Wi-Fi, then 16 for Bluetooth */
    DIGITAL_GAIN = FE + 0x014,    /* one signed byte per entry, quarter dB */
    DIGITAL_WORDS = 8,
    FE_IQ = FE + 0x07C,
    IQ_TX = 0x7FFu,               /* 4:0 and 10:5 TX correction */
    MEM_ADDR = FE + 0x0C8,
    MEM_DATA = FE + 0x0CC,
    MEM_LOW = 0x1000Fu,           /* write the low word of a gain entry */
    MEM_HIGH = 0x100F0u,
    MEM_PROGRAM = 0x2000Fu,       /* write a sequencer word */
    MEM_STROBES = 3u << 16,
    RANGE_ON_OFF = FE + 0x0E4,    /* first and last word: TX on 15:0, TX off 31:16 */
    RANGE_PA = FE + 0x0E8,        /* PA on 15:0, PA off 31:16 */
    FIRST_ON = 7,
    FIRST_OFF = 15,
    FIRST_PA_ON = 18,
    FIRST_PA_OFF = 21,
    PBUS_CMD = FE + 0x104,        /* 0 manual, 1 start, 4:2 block, 14:6 value, 16:15 reg */
    PBUS_MANUAL = 1u << 0,
    PBUS_START = 1u << 1,
    PBUS_FIELDS = 0x1FFFCu,
    PBUS_MODE = FE + 0x10C,
    PBUS_WORK = 1u << 27,
    TX_STEPS = 1u << 2 | 1u << 4, /* cleared to keep the PA closed */
    FORCE = FE + 0x110,           /* 11:10 transmitter: 0 automatic, 2 off, 3 on */
    FORCE_TX = 3u << 10,
    FORCE_TX_OFF = 2u << 10,
    LINES_4 = FE + 0x120,         /* 8:0 block 4 reg 1 */
    LINES_5 = FE + 0x124,         /* 8:0 block 5 reg 1, 17:9 block 4 reg 2 */
    RTC_DIG_PWC = 0x60008090u,
    RTC_DIG_ISO = 0x60008094u,
    WIFI_POWER_OFF = 1u << 17,
    WIFI_ISOLATE = 1u << 28,

    DC_CENTRE = 0x100,
    PA_MAX = 0x7F,
    SETTLE_US = 5,
    LAST_RATE = 15,
};

static const uint32_t PBUS_BUSY = 1u << 31; /* in FORCE */

static analog_t bus(const phy_t *phy)
{
    return (analog_t){phy->config.io, phy->config.context, false};
}

static uint32_t rd(const analog_t *a, uint32_t address)
{
    return analog_mmio_read(a, address);
}

static void wr(const analog_t *a, uint32_t address, uint32_t value)
{
    analog_mmio_write(a, address, value);
}

static void field(const analog_t *a, uint32_t address, uint32_t mask, uint32_t value)
{
    wr(a, address, (rd(a, address) & ~mask) | (value & mask));
}

/* Two plain writes. Nothing here can wait. */
static void hold(phy_tx_t *tx, const analog_t *a)
{
    tx->released = false;
    field(a, FORCE, FORCE_TX, FORCE_TX_OFF);
    field(a, PBUS_MODE, TX_STEPS, 0);
}

static bool lines_zero(const analog_t *a)
{
    return !(rd(a, LINES_4) & 0x1FFu) && !(rd(a, LINES_5) & 0x3FFFFu);
}

/* Set one line of the transmit blocks to zero by hand. */
static bool line_zero(const analog_t *a, unsigned block, unsigned reg)
{
    field(a, PBUS_CMD, PBUS_FIELDS | PBUS_START, block << 2 | reg << 15 | PBUS_START);
    bool done = false;
    for (unsigned i = 0; i < PHY_SPIN && !done; i++)
        done = !(rd(a, FORCE) & PBUS_BUSY);
    field(a, PBUS_CMD, PBUS_START, 0);
    return done;
}

phy_status_t phy_tx_off(phy_tx_t *tx)
{
    if (tx->cut || !tx->phy)
        return PHY_TX_NOT_OFF;
    analog_t a = bus(tx->phy);
    hold(tx, &a);
    analog_delay(&a, SETTLE_US);
    if (lines_zero(&a))
        return PHY_OK;
    /* The PA first, then the stage before it. */
    field(&a, PBUS_MODE, PBUS_WORK, 0);
    field(&a, PBUS_CMD, PBUS_MANUAL, PBUS_MANUAL);
    bool done = line_zero(&a, 5, 1) && line_zero(&a, 4, 1) && line_zero(&a, 4, 2);
    field(&a, PBUS_CMD, PBUS_MANUAL, 0);
    field(&a, PBUS_MODE, PBUS_WORK, PBUS_WORK);
    tx->phy->tx = NULL; /* something was wrong: set up again before use */
    if (done && lines_zero(&a))
        return PHY_OK;
    field(&a, RTC_DIG_ISO, WIFI_ISOLATE, WIFI_ISOLATE);
    field(&a, RTC_DIG_PWC, WIFI_POWER_OFF, WIFI_POWER_OFF);
    tx->cut = true;
    tx->phy->started = false;
    tx->phy->channel = 0;
    return PHY_TX_NOT_OFF;
}

/* A sequencer word sets a line: mask 8:0, value 17:9, register 19:18,
 * block 22:20. With 23:20 all ones it loads a field of the gain entry
 * instead, and 19:16 say which; field 3 is the PA gain code. */
static bool is_load(uint32_t w, unsigned what)
{
    return w == (0xF0u | what) << 16;
}

static bool sets(uint32_t w, unsigned block, unsigned reg, unsigned *value)
{
    *value = w >> 9 & 0x1FFu;
    return w >> 18 == (block << 2 | reg) && (w & 0x1FFu) == 0x1FFu;
}

/* No word may drive a transmit line outside the PA-on program, the PA code
 * comes from the gain entry alone, TX off clears the mode and the power
 * line, and PA off clears both PA lines. */
static bool programs_ok(const phy_tx_cal_t *c)
{
    if (!c->on_count || c->on_count > PHY_TX_ON_WORDS || !c->off_count ||
        c->off_count > PHY_TX_OFF_WORDS || !c->pa_on_count ||
        c->pa_on_count > PHY_TX_PA_ON_WORDS || c->pa_off_count != PHY_TX_PA_OFF_WORDS)
        return false;
    unsigned v, off = 0, loads = 0;
    for (unsigned i = 0; i < c->on_count; i++) {
        uint32_t w = c->on[i];
        if (is_load(w, 0) || is_load(w, 1) || is_load(w, 2) || is_load(w, 4) ||
            sets(w, 0, 1, &v) || sets(w, 1, 1, &v) || sets(w, 1, 2, &v) ||
            (sets(w, 4, 2, &v) && !v))
            continue;
        return false;
    }
    for (unsigned i = 0; i < c->off_count; i++) {
        uint32_t w = c->off[i];
        if (sets(w, 0, 1, &v) && !v)
            off |= 1;
        else if (sets(w, 1, 1, &v) && !v)
            off |= 2;
        else if (!sets(w, 1, 2, &v) || v)
            return false;
    }
    for (unsigned i = 0; i < c->pa_on_count; i++) {
        uint32_t w = c->pa_on[i];
        loads += is_load(w, 3);
        if (!(is_load(w, 3) || sets(w, 1, 1, &v) || (sets(w, 4, 1, &v) && v <= PA_MAX) ||
              (sets(w, 5, 1, &v) && !v)))
            return false;
    }
    unsigned cleared = 0;
    for (unsigned i = 0; i < c->pa_off_count; i++)
        for (unsigned block = 4; block <= 5; block++)
            if (sets(c->pa_off[i], block, 1, &v) && !v)
                cleared |= 1u << block;
    return off == 3 && loads == 1 && cleared == (1u << 4 | 1u << 5);
}

/* The last halfword belongs to no entry. */
static uint32_t digital_mask(unsigned word)
{
    return word == DIGITAL_WORDS - 1 ? 0xFFFFu : 0xFFFFFFFFu;
}

static uint32_t digital_word(phy_tx_gain_t gain)
{
    return (uint8_t)gain.digital * 0x01010101u;
}

static uint32_t mix(uint32_t sum, uint32_t value)
{
    for (unsigned i = 0; i < 4; i++)
        sum = (sum ^ (value >> 8 * i & 0xFFu)) * 16777619u; /* FNV-1a */
    return sum;
}

static uint32_t mix_program(uint32_t sum, const uint32_t *words, unsigned count, unsigned most)
{
    sum = mix(sum, count);
    for (unsigned i = 0; i < count && i < most; i++)
        sum = mix(sum, words[i]);
    return sum;
}

uint32_t phy_tx_setting(const phy_tx_cal_t *c)
{
    uint32_t sum = mix(2166136261u, c->cap[0] | (uint32_t)c->cap[1] << 8);
    sum = mix_program(sum, c->on, c->on_count, PHY_TX_ON_WORDS);
    sum = mix_program(sum, c->off, c->off_count, PHY_TX_OFF_WORDS);
    sum = mix_program(sum, c->pa_on, c->pa_on_count, PHY_TX_PA_ON_WORDS);
    return mix_program(sum, c->pa_off, c->pa_off_count, PHY_TX_PA_OFF_WORDS);
}

static void write_program(const analog_t *a, unsigned first, const uint32_t *words, unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        wr(a, MEM_DATA, words[i]);
        wr(a, MEM_ADDR, (first + i) << 8 | MEM_PROGRAM);
        field(a, MEM_ADDR, MEM_STROBES, 0);
    }
}

static uint32_t range(unsigned first, unsigned count)
{
    return first | (first + count - 1) << 8;
}

/* Every entry the hardware can pick gets the same gain, so neither the
 * rate of a frame nor that of an acknowledgement changes the power. */
static void write_gain(const analog_t *a, phy_tx_gain_t gain)
{
    /* Low word: 31:21 IQ, 20:12 and 11:3 DC 1 for I and Q, 2:0 DC 2 I high.
     * High word: 31:26 DC 2 I low, 25:17 DC 2 Q, 16:10 PA code, 8:0
     * baseband gain, 0 being the lowest. */
    uint32_t low = (uint32_t)DC_CENTRE << 12 | DC_CENTRE << 3 | DC_CENTRE >> 6;
    uint32_t high = (uint32_t)(DC_CENTRE & 0x3F) << 26 | (uint32_t)DC_CENTRE << 17 |
                    (uint32_t)gain.pa << 10;
    for (uint32_t i = TX_BASE; i < TX_BASE + TX_ENTRIES; i++) {
        wr(a, MEM_DATA, high);
        wr(a, MEM_ADDR, i << 8 | MEM_HIGH);
        wr(a, MEM_DATA, low);
        wr(a, MEM_ADDR, i << 8 | MEM_LOW);
    }
    field(a, MEM_ADDR, MEM_STROBES, 0);
    for (unsigned i = 0; i < DIGITAL_WORDS; i++)
        field(a, DIGITAL_GAIN + 4 * i, digital_mask(i), digital_word(gain));
    field(a, FE_IQ, IQ_TX, 0);
}

/* What can be read back is as set up, and the transmitter is held off. */
static bool settings_hold(const analog_t *a, const phy_tx_t *tx)
{
    for (unsigned i = 0; i < DIGITAL_WORDS; i++)
        if ((rd(a, DIGITAL_GAIN + 4 * i) ^ digital_word(tx->gain)) & digital_mask(i))
            return false;
    return rd(a, RANGE_ON_OFF) == tx->range[0] && rd(a, RANGE_PA) == tx->range[1] &&
           (rd(a, FE_BASE) >> 18 & 0xFFu) == TX_BASE && !(rd(a, TONE) & TONE_ON) &&
           !(rd(a, FE_IQ) & IQ_TX) && (rd(a, FORCE) & FORCE_TX) == FORCE_TX_OFF &&
           !(rd(a, PBUS_MODE) & TX_STEPS);
}

_Static_assert((int)PHY_GAINS <= (int)TX_BASE, "the receive ladder shares the memory and must end below");

static phy_status_t set_up(phy_tx_t *tx, analog_t *a, const phy_tx_cal_t *cal)
{
    if (!cal || tx->gain.pa != PHY_TX_PA || tx->gain.digital > 0 || !programs_ok(cal) ||
        (rd(a, FE_BASE) >> 18 & 0xFFu) != TX_BASE)
        return PHY_TX_REFUSED;
    tx->setting = phy_tx_setting(cal);
    write_gain(a, tx->gain);
    write_program(a, FIRST_ON, cal->on, cal->on_count);
    write_program(a, FIRST_OFF, cal->off, cal->off_count);
    write_program(a, FIRST_PA_ON, cal->pa_on, cal->pa_on_count);
    write_program(a, FIRST_PA_OFF, cal->pa_off, cal->pa_off_count);
    tx->range[0] = range(FIRST_ON, cal->on_count) | range(FIRST_OFF, cal->off_count) << 16;
    tx->range[1] = range(FIRST_PA_ON, cal->pa_on_count) |
                   range(FIRST_PA_OFF, cal->pa_off_count) << 16;
    wr(a, RANGE_ON_OFF, tx->range[0]);
    wr(a, RANGE_PA, tx->range[1]);
    for (unsigned i = 0; i < 2 && !a->timed_out; i++) {
        analog_write(a, BLOCK_PA, (uint8_t)(1 + i), cal->cap[i]);
        if (!a->timed_out && analog_read(a, BLOCK_PA, (uint8_t)(1 + i)) != cal->cap[i])
            return a->timed_out ? PHY_TIMEOUT : PHY_CAL_FAILED;
    }
    if (a->timed_out)
        return PHY_TIMEOUT;
    return settings_hold(a, tx) ? PHY_OK : PHY_CAL_FAILED;
}

phy_status_t phy_tx_open(phy_tx_t *tx, phy_t *phy, const phy_tx_cal_t *cal, phy_tx_gain_t gain,
                         const phy_tx_evidence_t *evidence)
{
    *tx = (phy_tx_t){.gain = gain};
    if (!phy || !phy->started)
        return PHY_TX_REFUSED;
    tx->phy = phy;
    phy->tx = NULL;
    if (evidence)
        tx->evidence = *evidence;
    phy_status_t s = phy_tx_off(tx);
    if (s != PHY_OK)
        return s;
    analog_t a = bus(phy);
    s = set_up(tx, &a, cal);
    if (s == PHY_OK)
        phy->tx = tx;
    phy_status_t off = phy_tx_off(tx);
    if (off != PHY_OK)
        return off;
    /* A line had to be cleared by hand: do not trust the set-up. */
    return s == PHY_OK && !phy->tx ? PHY_TX_NOT_OFF : s;
}

/* The least margin the evidence needs, or 0 if it does not count. */
static unsigned least_margin(const phy_tx_evidence_t *e)
{
    switch (e->basis) {
    case PHY_TX_BY_DETECTOR:
        return PHY_TX_DETECTOR_MARGIN;
    case PHY_TX_BY_RECEIVER:
        return PHY_TX_RECEIVER_MARGIN;
    case PHY_TX_BY_SUBSTITUTION:
        if (!e->same_setup || e->references < PHY_TX_REFERENCES ||
            e->positions < PHY_TX_POSITIONS || e->frames < PHY_TX_FRAMES)
            return 0;
        return PHY_TX_SUBSTITUTION_MARGIN;
    case PHY_TX_UNPROVEN:
        break;
    }
    return 0;
}

static int vouched(const phy_tx_t *tx, unsigned channel)
{
    const phy_t *phy = tx->phy;
    const phy_tx_evidence_t *e = &tx->evidence;
    if (tx->cut || !phy || phy->tx != tx || !phy->started)
        return PHY_TX_NO_POWER;
    if (channel < 1 || channel > PHY_CHANNELS || channel != phy->channel ||
        !(e->channels >> channel & 1u))
        return PHY_TX_NO_POWER;
    unsigned least = least_margin(e);
    if (!least || e->margin < least || e->measured < PHY_TX_FLOOR)
        return PHY_TX_NO_POWER;
    if (e->setting != tx->setting || e->gain.pa != tx->gain.pa ||
        e->gain.digital != tx->gain.digital)
        return PHY_TX_NO_POWER;
    if (!phy->tsens_raw || !e->tsens_raw)
        return PHY_TX_NO_POWER; /* a sensor that failed says nothing */
    int moved = (phy->tsens_raw - e->tsens_raw) * 4386 / 1000; /* 0.1 degrees C */
    int beyond = (moved < 0 ? -moved : moved) - PHY_TX_DRIFT;
    int bound = e->measured + e->margin;
    if (!e->this_board)
        bound += PHY_TX_SPREAD;
    if (beyond > 0) {
        if (e->this_board)
            return PHY_TX_NO_POWER;
        bound += (beyond + PHY_TX_SLOPE_STEP - 1) / PHY_TX_SLOPE_STEP * PHY_TX_SLOPE;
    }
    return bound <= PHY_TX_CEILING ? bound : PHY_TX_NO_POWER;
}

int phy_tx_power(const phy_tx_t *tx, unsigned channel, unsigned rate)
{
    /* Rate codes 0 to 3 are 1 to 11 Mbit/s, 8 to 15 are 6 to 54. */
    if (!tx || !tx->released || channel != tx->channel || rate > LAST_RATE ||
        (rate > 3 && rate < 8))
        return PHY_TX_NO_POWER;
    return vouched(tx, channel);
}

phy_status_t phy_tx_release(phy_tx_t *tx)
{
    if (!tx->phy || tx->cut)
        return PHY_TX_REFUSED;
    unsigned channel = tx->phy->channel;
    if (vouched(tx, channel) == PHY_TX_NO_POWER) {
        phy_status_t s = phy_tx_off(tx);
        return s != PHY_OK ? s : PHY_TX_REFUSED;
    }
    analog_t a = bus(tx->phy);
    if (!settings_hold(&a, tx) || !lines_zero(&a)) {
        phy_status_t s = phy_tx_off(tx);
        return s != PHY_OK ? s : PHY_CAL_FAILED;
    }
    tx->channel = channel;
    field(&a, PBUS_MODE, TX_STEPS, TX_STEPS);
    field(&a, FORCE, FORCE_TX, 0);
    tx->released = true;
    return PHY_OK;
}

phy_status_t phy_tx_tune(phy_tx_t *tx, unsigned channel)
{
    bool released = tx->released;
    phy_status_t s = phy_tx_off(tx);
    if (s != PHY_OK)
        return s;
    void *owner = tx->phy->tx; /* NULL if the hold had to clear a line */
    s = phy_tune(tx->phy, channel);
    tx->phy->tx = owner;
    if (s != PHY_OK || !released)
        return s;
    return phy_tx_release(tx);
}
#endif
