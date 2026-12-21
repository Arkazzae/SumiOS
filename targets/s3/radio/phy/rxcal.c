/* Receive calibration without a transmit path. Sources and evidence
 * levels are in ../notes/phy.md, "Receive calibration".
 *
 * The DC loop drives the receive lines of the pbus (blocks 0 to 3) by
 * hand and reads the mean of I and Q from the IQ estimator. It never
 * writes a TX line (blocks 4 and 5): it reads them back and refuses to
 * run unless they are zero. */
#include "rxcal.h"

enum {
    FE = 0x60006000u,
    FE_IQ = FE + 0x07C,
    IQ_RX_MASK = 0x3FFF1800u,     /* RX correction fields and enables */
    IQ_RX_NEUTRAL = 0x38001800u,  /* enables on, correction zero */
    FE_GAIN_ADDR = FE + 0x0C8,
    FE_GAIN_DATA = FE + 0x0CC,
    GAIN_WRITE = 1u << 16,
    PBUS_CMD = FE + 0x104,        /* 0 manual, 1 start, 4:2 block, 14:6 value, 16:15 reg */
    PBUS_MANUAL = 1u << 0,
    PBUS_START = 1u << 1,
    PBUS_FIELDS = 0x1FFFCu,
    PBUS_MODE = FE + 0x10C,
    PBUS_WORK = 1u << 27,
    PBUS_STATUS = FE + 0x110,     /* 31 busy, 15:14 RX clock */
    RX_CLOCK = 3u << 14,
    PBUS_READ_120 = FE + 0x120,   /* 8:0 block 4 reg 1 */
    PBUS_READ_124 = FE + 0x124,   /* 8:0 block 5 reg 1, 17:9 block 4 reg 2 */
    EST_CTRL = FE + 0x144,        /* 0 enable, 1 start; 4096 samples already set */
    EST_ENABLE = 1u << 0,
    EST_START = 1u << 1,
    EST_SUM_I = FE + 0x15C,
    EST_SUM_Q = FE + 0x160,
    EST_POWER = FE + 0x164,
    EST_STATUS = FE + 0x174,
    EST_DONE = 1u << 16,
    AGC_FORCE = 0x6001C02Cu,      /* 31:24 forced gain state, 23 trigger */
    AGC_TRIGGER = 1u << 23,
    AGC_MANUAL = 0x46u << 24,
    AGC_AUTO = 0x32u << 24,
    BB_CFG = 0x6002600Cu,         /* 1 Wi-Fi baseband enable */
    BB_WIFI = 1u << 1,
};

static const uint32_t PBUS_BUSY = 1u << 31;

/* Receive lines of the pbus, as block and register fields of PBUS_CMD. */
typedef enum {
    LINE_FE_GAIN = 0u << 2 | 1u << 15,
    LINE_BB_POWER = 1u << 2 | 1u << 15,
    LINE_BB_GAIN = 1u << 2 | 2u << 15,
    LINE_DC1_I = 2u << 2 | 1u << 15,
    LINE_DC1_Q = 3u << 2 | 1u << 15,
    LINE_DC2_I = 2u << 2 | 2u << 15,
    LINE_DC2_Q = 3u << 2 | 2u << 15,
} line_t;

enum {
    FE_ON = 0x180,          /* front end powered, gain byte in 6:0 */
    BB_ON = 0x189,          /* baseband receive path powered */
    STAGE_ONE = 1,          /* pattern with only the first baseband stage */
    DC_CENTRE = 0x100,
    DC_MAX = 0x1FF,
    DC_PROBE = 16,          /* codes between the two slope points */
    DC_ROUNDS = 5,
    DC_ACCEPT = 3,          /* codes of residual that still count as nulled */
    SLOPE_MIN = 64,         /* 1/16 units per DC_PROBE codes: 1/4 unit per code */
    SETTLE_US = 20,
    EST_POLLS = 2000,       /* 1 us each */
    EST_TRIES = 12,
    EST_MEAN = 4,
    /* Error of a mean over about 1000 independent samples: 1 unit at
     * variance 1024, 4 units at 16384. */
    QUIET = 1024,
    TOO_LOUD = 16384,
    RC_WAIT_US = 100,
    RC_MAX = 63,
    TRIM_MIN = 2,
    TRIM_MAX = 63,
};

typedef struct {
    int32_t v[2];           /* I, Q in 1/16 estimator units */
} pair_t;

static uint32_t rd(const analog_t *a, uint32_t address)
{
    return analog_mmio_read(a, address);
}

static void field(const analog_t *a, uint32_t address, uint32_t mask, uint32_t value)
{
    analog_mmio_write(a, address, (rd(a, address) & ~mask) | (value & mask));
}

/* One manual pbus command. Sets a->timed_out when it never finishes. */
static void line_set(analog_t *a, line_t line, unsigned value)
{
    field(a, PBUS_CMD, PBUS_FIELDS | PBUS_START, (uint32_t)line | value << 6 | PBUS_START);
    unsigned i = 0;
    while (rd(a, PBUS_STATUS) & PBUS_BUSY)
        if (++i == PHY_SPIN) {
            a->timed_out = true;
            break;
        }
    field(a, PBUS_CMD, PBUS_START, 0);
}

static bool tx_lines_off(const analog_t *a)
{
    return !(rd(a, PBUS_READ_120) & 0x1FFu) && !(rd(a, PBUS_READ_124) & 0x3FFFFu);
}

/* Baseband gain line: the gain code's low nine bits in the line's order. */
static unsigned bb_line(unsigned stages)
{
    unsigned v = 0;
    for (unsigned i = 0; i < 6; i++)
        v |= (stages >> i & 1u) << (5 - i);
    return v; /* fine step 0 in bits 8:6 */
}

/* Mean of I and Q and the variance around it, one estimator run. */
static uint32_t estimate(analog_t *a, pair_t *mean)
{
    field(a, EST_CTRL, EST_ENABLE, EST_ENABLE);
    analog_delay(a, 1);
    field(a, EST_CTRL, EST_START, EST_START);
    field(a, AGC_FORCE, AGC_TRIGGER, AGC_TRIGGER);
    analog_delay(a, 1);
    field(a, AGC_FORCE, AGC_TRIGGER, 0);
    unsigned i = 0;
    while (!(rd(a, EST_STATUS) & EST_DONE)) {
        if (++i == EST_POLLS) {
            a->timed_out = true;
            break;
        }
        analog_delay(a, 1);
    }
    /* Sums carry six fraction bits, 4096 samples: 1/16 unit is bit 14. */
    int64_t square = 0;
    for (unsigned k = 0; k < 2; k++) {
        mean->v[k] = (int32_t)rd(a, k ? EST_SUM_Q : EST_SUM_I) / (1 << 14);
        square += (int64_t)mean->v[k] * mean->v[k];
    }
    int64_t variance = (int64_t)(rd(a, EST_POWER) >> 9) - (square >> 8);
    field(a, EST_CTRL, EST_START, 0);
    analog_delay(a, 1);
    field(a, EST_CTRL, EST_ENABLE, 0);
    return variance > 0 ? (uint32_t)variance : 0;
}

/* Mean over EST_MEAN quiet estimates. When the air is never quiet that
 * often, the quietest single one. */
static bool measure(analog_t *a, pair_t *mean)
{
    uint32_t best = UINT32_MAX;
    pair_t sum = {{0, 0}};
    unsigned quiet = 0;
    analog_delay(a, SETTLE_US);
    for (unsigned t = 0; t < EST_TRIES && quiet < EST_MEAN && !a->timed_out; t++) {
        pair_t p;
        uint32_t variance = estimate(a, &p);
        if (variance < best) {
            best = variance;
            *mean = p;
        }
        if (variance <= QUIET) {
            sum.v[0] += p.v[0];
            sum.v[1] += p.v[1];
            quiet++;
        }
    }
    if (quiet == EST_MEAN)
        *mean = (pair_t){{sum.v[0] / EST_MEAN, sum.v[1] / EST_MEAN}};
    return best <= TOO_LOUD && !a->timed_out;
}

/* How a DAC's leftover offset is seen. DAC 1 sits before the baseband
 * stages, so switching the first stage changes only its part. */
typedef enum { DAC1_BY_STAGE, DAC1_DIRECT, DAC2_DIRECT } view_t;

static bool residual(analog_t *a, view_t view, const uint16_t code[2], pair_t *r)
{
    line_set(a, view == DAC2_DIRECT ? LINE_DC2_I : LINE_DC1_I, code[0]);
    line_set(a, view == DAC2_DIRECT ? LINE_DC2_Q : LINE_DC1_Q, code[1]);
    if (view != DAC1_BY_STAGE)
        return measure(a, r);
    pair_t off;
    line_set(a, LINE_BB_GAIN, bb_line(0));
    if (!measure(a, &off))
        return false;
    line_set(a, LINE_BB_GAIN, bb_line(STAGE_ONE));
    if (!measure(a, r))
        return false;
    r->v[0] -= off.v[0];
    r->v[1] -= off.v[1];
    return true;
}

static int32_t size(int32_t v)
{
    return v < 0 ? -v : v;
}

/* Null both axes with one DAC. `code` holds the start and gets the
 * result. The slope is measured, so neither its size nor its sign is
 * assumed. */
static bool solve(analog_t *a, view_t view, uint16_t code[2])
{
    uint16_t now[2] = {code[0], code[1]};
    pair_t r, slope;
    for (unsigned k = 0; k < 2; k++)
        now[k] = now[k] > DC_MAX - DC_PROBE ? now[k] - DC_PROBE : now[k] + DC_PROBE;
    if (!residual(a, view, now, &slope) || !residual(a, view, code, &r))
        return false;
    int32_t best[2];
    for (unsigned k = 0; k < 2; k++) {
        slope.v[k] -= r.v[k];
        if (now[k] < code[k])
            slope.v[k] = -slope.v[k];
        if (size(slope.v[k]) < SLOPE_MIN)
            return false;
        now[k] = code[k];
        best[k] = size(r.v[k]);
    }
    for (unsigned n = 0; n < DC_ROUNDS; n++) {
        bool moved = false;
        for (unsigned k = 0; k < 2; k++) {
            int32_t s = slope.v[k], half = size(s) / 2;
            int32_t top = r.v[k] * DC_PROBE;
            int32_t next = now[k] - (top + (top < 0 ? -half : half)) / s;
            next = next < 0 ? 0 : next > DC_MAX ? DC_MAX : next;
            moved |= next != now[k];
            now[k] = (uint16_t)next;
        }
        if (!moved)
            break;
        if (!residual(a, view, now, &r))
            return false;
        for (unsigned k = 0; k < 2; k++)
            if (size(r.v[k]) < best[k]) {
                best[k] = size(r.v[k]);
                code[k] = now[k];
            }
    }
    for (unsigned k = 0; k < 2; k++)
        if (best[k] * DC_PROBE > size(slope.v[k]) * DC_ACCEPT)
            return false;
    return true;
}

static unsigned fe_byte(uint16_t gain)
{
    return gain >> 8 & 0x7Fu;
}

static unsigned stage_bits(uint16_t gain)
{
    return gain >> 3 & 0x1Fu;
}

/* Slot of `key`, or `used` when it is new. */
static unsigned slot(const phy_dc_t *t, unsigned used, unsigned key)
{
    unsigned i = 0;
    while (i < used && t[i].key != key)
        i++;
    return i;
}

/* Add the ladder's distinct front-end bytes or stage patterns. */
static bool collect(phy_dc_t *t, uint8_t *used, unsigned room, unsigned key)
{
    unsigned i = slot(t, *used, key);
    if (i == room)
        return false;
    if (i == *used) {
        t[i] = (phy_dc_t){.key = (uint8_t)key, .code = {DC_CENTRE, DC_CENTRE}};
        ++*used;
    }
    return true;
}

/* Slot of the stage set used to compare front-end gains: two stages, for
 * four times the resolution of the plain front end at little noise. */
static unsigned compare_set(const phy_t *phy)
{
    unsigned best = 0;
    for (unsigned i = 0; i < phy->bb_count; i++) {
        unsigned n = 0;
        for (unsigned v = phy->dc_bb[i].key; v; v >>= 1)
            n += v & 1u;
        if (n == 2)
            return i;
        if (n == 1)
            best = i;
    }
    return best;
}

/* First DAC 1 at the lowest gain, then DAC 2 for every stage set behind
 * it, then DAC 1 for the other front-end gains against those DAC 2
 * codes. An error in the first step moves all later codes alike, so the
 * total offset still cancels. */
static bool null_all(phy_t *phy, analog_t *a)
{
    phy_dc_t *fe = phy->dc_fe, *bb = phy->dc_bb;
    line_set(a, LINE_BB_POWER, BB_ON);
    line_set(a, LINE_FE_GAIN, FE_ON | fe[0].key);
    line_set(a, LINE_DC2_I, DC_CENTRE);
    line_set(a, LINE_DC2_Q, DC_CENTRE);
    if (!solve(a, DAC1_BY_STAGE, fe[0].code))
        return false;
    line_set(a, LINE_DC1_I, fe[0].code[0]);
    line_set(a, LINE_DC1_Q, fe[0].code[1]);
    for (unsigned i = 0; i < phy->bb_count; i++) {
        line_set(a, LINE_BB_GAIN, bb_line(bb[i].key));
        if (!solve(a, DAC2_DIRECT, bb[i].code))
            return false;
    }
    const phy_dc_t *set = &bb[compare_set(phy)];
    line_set(a, LINE_BB_GAIN, bb_line(set->key));
    line_set(a, LINE_DC2_I, set->code[0]);
    line_set(a, LINE_DC2_Q, set->code[1]);
    for (unsigned i = 1; i < phy->fe_count; i++) {
        fe[i].code[0] = fe[i - 1].code[0]; /* neighbours are close */
        fe[i].code[1] = fe[i - 1].code[1];
        line_set(a, LINE_FE_GAIN, FE_ON | fe[i].key);
        if (!solve(a, DAC1_DIRECT, fe[i].code))
            return false;
    }
    return !a->timed_out;
}

/* What the loops borrow from the running receiver. */
typedef struct {
    uint32_t agc, bb;
} borrowed_t;

/* Take the pbus by hand, unless a TX line is not zero. The reference
 * measures with the Wi-Fi baseband enabled, so it is on here too. */
static bool take(analog_t *a, borrowed_t *b)
{
    *b = (borrowed_t){rd(a, AGC_FORCE), rd(a, BB_CFG)};
    if (!tx_lines_off(a))
        return false;
    field(a, BB_CFG, BB_WIFI, BB_WIFI);
    field(a, AGC_FORCE, 0xFFu << 24, AGC_MANUAL);
    field(a, PBUS_STATUS, RX_CLOCK, RX_CLOCK);
    field(a, PBUS_MODE, PBUS_WORK, 0);
    field(a, PBUS_CMD, PBUS_MANUAL, PBUS_MANUAL);
    return tx_lines_off(a);
}

/* Give the pbus back. When the baseband was running, the AGC must pick a
 * gain again. */
static void give_back(analog_t *a, const borrowed_t *b)
{
    field(a, PBUS_CMD, PBUS_MANUAL, 0);
    field(a, PBUS_MODE, PBUS_WORK, PBUS_WORK);
    field(a, PBUS_STATUS, RX_CLOCK, 0);
    if (b->bb & BB_WIFI) {
        analog_delay(a, 1);
        field(a, AGC_FORCE, 0xFFu << 24, AGC_AUTO);
        field(a, AGC_FORCE, AGC_TRIGGER, AGC_TRIGGER);
        analog_delay(a, 2);
    }
    analog_mmio_write(a, AGC_FORCE, b->agc);
    analog_mmio_write(a, BB_CFG, b->bb);
}

static void lines_low(analog_t *a)
{
    line_set(a, LINE_BB_GAIN, 0);
    line_set(a, LINE_FE_GAIN, FE_ON);
}

phy_status_t rxcal_dc(phy_t *phy, analog_t *a)
{
    const phy_rx_cal_t *c = phy->config.rx_cal;
    phy->fe_count = phy->bb_count = 0;
    phy->top_done = 0;
    for (unsigned i = 0; i < c->gain_count; i++)
        if (!collect(phy->dc_fe, &phy->fe_count, PHY_FE_GAINS, fe_byte(c->gain[i])) ||
            !collect(phy->dc_bb, &phy->bb_count, PHY_BB_GAINS, stage_bits(c->gain[i])))
            return PHY_CAL_FAILED;
    if (!phy->fe_count)
        return PHY_NOT_CALIBRATED;
    borrowed_t b;
    if (!tx_lines_off(a))
        return PHY_TX_NOT_OFF;
    phy_status_t s = PHY_TX_NOT_OFF;
    if (take(a, &b)) {
        s = null_all(phy, a) ? PHY_OK : PHY_CAL_FAILED;
        lines_low(a);
        if (a->timed_out)
            s = PHY_TIMEOUT;
    }
    give_back(a, &b);
    return tx_lines_off(a) ? s : PHY_TX_NOT_OFF;
}

/* Front-end byte of the highest gain: the ladder's last step. */
static unsigned top_byte(const phy_rx_cal_t *c)
{
    return fe_byte(c->gain[c->gain_count - 1]);
}

/* At the highest front-end gain one code of DAC 1 is many units behind
 * the baseband stages, and the offset moves with the channel. DAC 2 acts
 * behind the stages, one unit per code, and every entry has its own:
 * null each stage set with it on the channel itself. */
static bool null_top(phy_t *phy, analog_t *a, int8_t (*top)[2])
{
    const phy_rx_cal_t *c = phy->config.rx_cal;
    unsigned fe = top_byte(c), used = 0;
    const phy_dc_t *t = &phy->dc_fe[slot(phy->dc_fe, phy->fe_count, fe)];
    for (unsigned i = 0; i < c->gain_count; i++)
        if (fe_byte(c->gain[i]) == fe)
            used |= 1u << slot(phy->dc_bb, phy->bb_count, stage_bits(c->gain[i]));
    line_set(a, LINE_BB_POWER, BB_ON);
    line_set(a, LINE_FE_GAIN, FE_ON | fe);
    line_set(a, LINE_DC1_I, t->code[0]);
    line_set(a, LINE_DC1_Q, t->code[1]);
    for (unsigned i = 0; i < phy->bb_count; i++) {
        if (!(used >> i & 1u))
            continue;
        const uint16_t *start = phy->dc_bb[i].code;
        uint16_t code[2] = {start[0], start[1]};
        line_set(a, LINE_BB_GAIN, bb_line(phy->dc_bb[i].key));
        if (!solve(a, DAC2_DIRECT, code))
            return false;
        for (unsigned k = 0; k < 2; k++) {
            int32_t d = (int32_t)code[k] - start[k];
            if (size(d) > INT8_MAX)
                return false;
            top[i][k] = (int8_t)d;
        }
    }
    return true;
}

/* Write the entries of the highest front-end gain, or all of them. */
static void write_entries(const phy_t *phy, const analog_t *a, unsigned channel, bool all)
{
    const phy_rx_cal_t *c = phy->config.rx_cal;
    for (uint32_t i = 0; i < c->gain_count; i++) {
        if (!all && fe_byte(c->gain[i]) != top_byte(c))
            continue;
        uint32_t low, high;
        rxcal_pack(phy, channel, c->gain[i], &low, &high);
        /* Word 1 then word 0 per index. */
        analog_mmio_write(a, FE_GAIN_DATA, high);
        analog_mmio_write(a, FE_GAIN_ADDR, (i << 8) + 0x100F0u);
        analog_mmio_write(a, FE_GAIN_DATA, low);
        analog_mmio_write(a, FE_GAIN_ADDR, (i << 8) + 0x1000Fu);
    }
    field(a, FE_GAIN_ADDR, GAIN_WRITE, 0);
}

phy_status_t rxcal_channel(phy_t *phy, analog_t *a, unsigned channel)
{
    if (!(phy->top_done >> channel & 1u)) {
        borrowed_t b;
        int8_t top[PHY_BB_GAINS][2] = {{0, 0}};
        if (!tx_lines_off(a))
            return PHY_TX_NOT_OFF;
        bool taken = take(a, &b), good = false;
        if (taken) {
            good = null_top(phy, a, top);
            lines_low(a);
        }
        give_back(a, &b);
        if (!taken || !tx_lines_off(a))
            return PHY_TX_NOT_OFF;
        if (a->timed_out)
            return PHY_TIMEOUT;
        /* A busy channel is no error: use the general codes and try again
         * at the next tune. */
        if (good) {
            for (unsigned i = 0; i < PHY_BB_GAINS; i++)
                for (unsigned k = 0; k < 2; k++)
                    phy->top[channel][i][k] = top[i][k];
            phy->top_done |= (uint16_t)(1u << channel);
        }
    }
    write_entries(phy, a, channel, false);
    return PHY_OK;
}

void rxcal_pack(const phy_t *phy, unsigned channel, uint16_t gain, uint32_t *low, uint32_t *high)
{
    unsigned set = slot(phy->dc_bb, phy->bb_count, stage_bits(gain));
    const uint16_t *d1 = phy->dc_fe[slot(phy->dc_fe, phy->fe_count, fe_byte(gain))].code;
    uint32_t d2[2] = {phy->dc_bb[set].code[0], phy->dc_bb[set].code[1]};
    if (phy->top_done >> channel & 1u && fe_byte(gain) == top_byte(phy->config.rx_cal))
        for (unsigned k = 0; k < 2; k++)
            d2[k] = (uint32_t)((int32_t)d2[k] + phy->top[channel][set][k]);
    *low = (uint32_t)gain << 17 | (uint32_t)d1[0] << 8 | d2[0] >> 1;
    *high = (d2[0] & 1u) << 31 | (uint32_t)d1[1] << 22 | d2[1] << 13;
}

void rxcal_gain_memory(const phy_t *phy, const analog_t *a)
{
    write_entries(phy, a, 0, true);
    field(a, FE_IQ, IQ_RX_MASK, IQ_RX_NEUTRAL);
}

phy_status_t rxcal_filters(phy_t *phy, analog_t *a)
{
    static const uint8_t TOP[8] = {0x14, 0x15, 0x16, 0x17, 0x1c, 0x1d, 0x1e, 0x1f};
    const phy_rx_cal_t *c = phy->config.rx_cal;
    analog_write_bits(a, BLOCK_ULP, 8, 2, 2, 1);
    analog_write_bits(a, BLOCK_BIAS, 4, 0, 0, 1);
    analog_write_bits(a, BLOCK_BIAS, 4, 3, 3, 0);
    analog_write_bits(a, BLOCK_BIAS, 4, 3, 3, 1); /* the edge starts the count */
    analog_delay(a, RC_WAIT_US);
    phy->rc_code = analog_read(a, BLOCK_BIAS, 5) & RC_MAX;
    analog_write_bits(a, BLOCK_ULP, 8, 2, 2, 0);
    analog_write_bits(a, BLOCK_BIAS, 4, 0, 0, 0);
    if (a->timed_out)
        return PHY_TIMEOUT;
    if (phy->rc_code == 0 || phy->rc_code == RC_MAX)
        return PHY_CAL_FAILED;
    for (unsigned i = 0; i < 8; i++) {
        int32_t t = (int32_t)((phy->rc_code + c->rc_offset) * (uint32_t)c->trim_ratio[i] >> 12) -
                    c->trim_offset;
        analog_write(a, BLOCK_TOP, TOP[i],
                     (uint8_t)(t < TRIM_MIN ? TRIM_MIN : t > TRIM_MAX ? TRIM_MAX : t));
    }
    return a->timed_out ? PHY_TIMEOUT : PHY_OK;
}
