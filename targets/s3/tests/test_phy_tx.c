/* The transmit set-up of the PHY against a register model. It is built
 * with PHY_TRANSMIT=1 and PHY_TX_PA=9; phy_quiet.py checks the build without it.
 *
 * The model fails on a write outside the listed registers, on any command
 * to a pbus line other than "transmit block to zero", and on any access to
 * the front end after its power was cut. It can hang every handshake from
 * any poll on. Sequencer words and tuning values here are made up.
 *
 * Built again without -DPHY_TX_PA and with PHY_TX_DATA, it checks the data
 * of the product instead, empty or complete. */
#include "test.h"
#include "../radio/phy/txdata.h"
#include "../radio/phy/analog.h"
#include <string.h>

enum {
    WORDS = 1024,
    FE = 0x60006000u,
    FORCE = FE + 0x110, MODE = FE + 0x10C, COMMAND = FE + 0x104,
    LINES_4 = FE + 0x120, LINES_5 = FE + 0x124,
    PWC = 0x60008090u, ISO = 0x60008094u,
    NEVER = 1000000000,
};

static struct {
    uint32_t addr[WORDS], value[WORDS];
    unsigned used;
    uint8_t analog[256][64];
    uint32_t gain[256][2], program[64];
    unsigned line41, line51, line42;
    bool stuck;              /* the lines ignore commands */
    bool tuning;             /* phy_tune runs: its own registers are allowed */
    bool cap_lost;           /* writes to the tuning registers do not land */
    unsigned reads, forbidden, loose, commands, polls, hang_from;
} m;

static uint32_t *slot(uint32_t a)
{
    for (unsigned i = 0; i < m.used; i++)
        if (m.addr[i] == a)
            return &m.value[i];
    if (m.used == WORDS) {
        printf("model is full\n");
        exit(EXIT_FAILURE);
    }
    m.addr[m.used] = a;
    m.value[m.used] = 0;
    return &m.value[m.used++];
}

static bool cut(void)
{
    return *slot(PWC) >> 17 & 1;
}

static bool held(void)
{
    return (*slot(FORCE) >> 10 & 3) == 2 && !(*slot(MODE) & 0x14);
}

static bool lines_zero(void)
{
    return !m.line41 && !m.line51 && !m.line42;
}

static bool safe(void)
{
    return cut() || (held() && lines_zero());
}

static bool hangs(void)
{
    return m.polls++ >= m.hang_from;
}

static uint8_t analog_get(uint8_t block, uint8_t reg)
{
    if (block == 0x62 && reg == 7)
        return 3;
    if (block == 0x62 && reg == 5)
        return 0xd0;
    if (block == 0x62 && reg == 0x0c) {
        int cap = m.analog[0x62][1];
        return cap <= 0xc8 ? 4 : cap >= 0xd4 ? 8 : 0;
    }
    return m.analog[block][reg & 63];
}

static uint32_t reg_read(void *context, uint32_t a)
{
    (void)context;
    uint32_t v = *slot(a);
    m.reads++;
    if (cut() && a >= FE && a < FE + 0x1000)
        m.forbidden++;
    if (a == ANALOG_HOST0 || a == ANALOG_HOST1)
        return hangs() ? v | ANALOG_BUSY : v & ~ANALOG_BUSY;
    if (a == FORCE && *slot(COMMAND) & 2)
        return hangs() ? v | 1u << 31 : v;
    if (a == ANALOG_CONF0)
        return 0; /* phy_start stops here */
    if (a == LINES_4)
        return m.line41;
    if (a == LINES_5)
        return m.line51 | m.line42 << 9;
    return v;
}

static bool listed(uint32_t a)
{
    return (a >= FE + 0x014 && a <= FE + 0x030) || a == FE + 0x07C || a == FE + 0x0C8 ||
           a == FE + 0x0CC || a == FE + 0x0E4 || a == FE + 0x0E8 || a == COMMAND || a == MODE ||
           a == FORCE || a == PWC || a == ISO || a == ANALOG_HOST0 || a == ANALOG_HOST1 ||
           a == ANALOG_GATE || a == ANALOG_ENABLE;
}

static void command(uint32_t v)
{
    unsigned block = v >> 2 & 7, value = v >> 6 & 0x1ff, reg = v >> 15 & 3;
    m.commands++;
    bool ours = (block == 4 && (reg == 1 || reg == 2)) || (block == 5 && reg == 1);
    if (!ours || value || !(v & 1) || *slot(MODE) >> 27 & 1) {
        m.forbidden++;
        return;
    }
    if (m.stuck)
        return;
    *(block == 5 ? &m.line51 : reg == 1 ? &m.line41 : &m.line42) = value;
}

static void reg_write(void *context, uint32_t a, uint32_t v)
{
    (void)context;
    uint32_t old = *slot(a);
    if (!listed(a) && !m.tuning)
        m.forbidden++;
    if (cut() && a >= FE && a < FE + 0x1000)
        m.forbidden++;
    /* The path changes only while the transmitter is held off. */
    if (!held() && a != FORCE && a != MODE)
        m.loose++;
    if (a == FORCE && ((v >> 10 & 3) == 1 || (v >> 10 & 3) == 3 || (v ^ old) & ~(3u << 10)))
        m.forbidden++;
    if (a == MODE && (v ^ old) & ~(1u << 27 | 0x14u))
        m.forbidden++;
    if (a == FE + 0x07C && (v ^ old) & ~0x7ffu)
        m.forbidden++; /* the receive half */
    if (a == FE + 0x030 && (v ^ old) >> 16)
        m.forbidden++;
    if (a == PWC && ((v ^ old) & ~(1u << 17) || !(*slot(ISO) >> 28 & 1)))
        m.forbidden++;
    if (a == COMMAND && v & 2 && !(old & 2))
        command(v);
    if (a == FE + 0x0C8 && v & 1u << 16)
        m.gain[v >> 8 & 0xff][v & 0xf0 ? 1 : 0] = *slot(FE + 0x0CC);
    if (a == FE + 0x0C8 && v & 1u << 17)
        m.program[v >> 8 & 63] = *slot(FE + 0x0CC);
    if (a == ANALOG_HOST0 || a == ANALOG_HOST1) {
        uint8_t block = (uint8_t)v, reg = (uint8_t)(v >> 8);
        if (v & ANALOG_WRITE) {
            if (!m.tuning && (block != 0x6B || (reg != 1 && reg != 2)))
                m.forbidden++;
            if (!m.cap_lost || block != 0x6B)
                m.analog[block][reg & 63] = (uint8_t)(v >> 16);
        } else {
            v = (v & 0xffffu) | (uint32_t)analog_get(block, reg) << 16;
        }
    }
    if (a == 0x6000E0C4u)
        *slot(0x6000E170u) = (v & 0xfeu) << 16;
    *slot(a) = v;
    if (cut())
        m.line41 = m.line51 = m.line42 = 0;
}

static void delay(void *context, unsigned us)
{
    (void)context, (void)us;
}

static const phy_io_t IO = {reg_read, reg_write, delay};

#define SET(block, reg, value) ((block) << 20 | (reg) << 18 | (uint32_t)(value) << 9 | 0x1ffu)
#define LOAD(what) (0xF00000u | (what) << 16)

static const phy_tx_cal_t CAL = {
    .on = {SET(0, 1, 2), SET(1, 1, 0x33), LOAD(0), LOAD(1)}, .on_count = 4,
    .off = {SET(0, 1, 0), SET(1, 1, 0)}, .off_count = 2,
    .pa_on = {SET(4, 1, 0x15), LOAD(3)}, .pa_on_count = 2,
    .pa_off = {SET(5, 1, 0), SET(4, 1, 0)}, .pa_off_count = 2,
    .cap = {0x2a, 0x35},
};
static const phy_tx_gain_t GAIN = {.pa = 0x09, .digital = -6};
static phy_tx_evidence_t EVIDENCE = { /* main() adds the setting */
    .basis = PHY_TX_BY_RECEIVER, .gain = {.pa = 0x09, .digital = -6},
    .channels = 1u << 6 | 1u << 11, .measured = -50, .margin = 60, .tsens_raw = 115,
    .this_board = true,
};
static phy_t phy;
static phy_tx_t tx;

/* A started PHY on channel 6 with the reset values the code relies on. */
static void fresh(void)
{
    memset(&m, 0, sizeof m);
    m.hang_from = NEVER;
    *slot(FE) = 0x06828040u;
    *slot(FE + 0x07C) = 0xc0012d45u;
    *slot(FE + 0x030) = 0xabcd0000u;
    *slot(FE + 0x0C8) = 0xf;
    *slot(MODE) = 0x7fffdfffu;
    *slot(FORCE) = 0x01000050u;
    phy = (phy_t){.config = {.io = &IO}, .channel = 6, .tsens_raw = 117,
                  .started = true};
    memset(&tx, 0, sizeof tx);
}

static phy_status_t open_with(const phy_tx_evidence_t *e)
{
    fresh();
    return phy_tx_open(&tx, &phy, &CAL, GAIN, e);
}

static void clean(int line)
{
    if (m.forbidden || m.loose || !safe()) {
        printf("line %d: forbidden %u, loose %u, safe %d\n", line, m.forbidden, m.loose, safe());
        test_failures++;
    }
}
#define CLEAN() clean(__LINE__)

static void test_open(void)
{
    CHECK_EQ(open_with(NULL), PHY_OK);
    CLEAN();
    CHECK_EQ(m.commands, 0); /* the set-up drives no line */
    CHECK(!cut());
    for (unsigned i = 0; i < 256; i++) {
        bool ours = i >= 0xA0 && i < 0xC0;
        CHECK_EQ(m.gain[i][0], ours ? 0x100804u : 0);
        CHECK_EQ(m.gain[i][1], ours ? 0x100u << 17 | 9u << 10 : 0);
    }
    for (unsigned i = 0; i < 7; i++)
        CHECK_EQ(*slot(FE + 0x014 + 4 * i), 0xfafafafau);
    CHECK_EQ(*slot(FE + 0x030), 0xabcdfafau);
    CHECK_EQ(*slot(FE + 0x07C), 0xc0012800u);
    /* Ranges are first and last word of each program. */
    CHECK_EQ(*slot(FE + 0x0E4), 0x100f0a07u);
    CHECK_EQ(*slot(FE + 0x0E8), 0x16151312u);
    for (unsigned i = 0; i < 64; i++)
        CHECK_EQ(m.program[i], i >= 7 && i < 11    ? CAL.on[i - 7]
                               : i >= 15 && i < 17 ? CAL.off[i - 15]
                               : i >= 18 && i < 20 ? CAL.pa_on[i - 18]
                               : i >= 21 && i < 23 ? CAL.pa_off[i - 21]
                                                   : 0);
    CHECK_EQ(*slot(FE + 0x0C8) >> 16 & 3, 0);
    CHECK_EQ(m.analog[0x6B][1], 0x2a);
    CHECK_EQ(m.analog[0x6B][2], 0x35);
}

/* Inputs that may not reach the hardware. */
static void refuse_cal(const phy_tx_cal_t *cal, phy_tx_gain_t gain, int line)
{
    fresh();
    phy_status_t s = phy_tx_open(&tx, &phy, cal, gain, &EVIDENCE);
    bool wrote = m.gain[0xA0][1] || m.program[7] || m.program[18];
    if (s != PHY_TX_REFUSED || wrote || phy_tx_release(&tx) != PHY_TX_REFUSED ||
        phy_tx_power(&tx, 6, 0) != PHY_TX_NO_POWER) {
        printf("line %d: input accepted, status %d\n", line, s);
        test_failures++;
    }
    clean(line);
}

static void test_inputs(void)
{
    refuse_cal(NULL, GAIN, __LINE__);
    refuse_cal(&CAL, (phy_tx_gain_t){.pa = 0x80}, __LINE__);
    refuse_cal(&CAL, (phy_tx_gain_t){.pa = 0}, __LINE__);
    refuse_cal(&CAL, (phy_tx_gain_t){.pa = 10}, __LINE__);
    refuse_cal(&CAL, (phy_tx_gain_t){.pa = 9, .digital = 1}, __LINE__);
    phy_tx_cal_t c;
#define BAD(change) do { c = CAL; change; refuse_cal(&c, GAIN, __LINE__); } while (0)
    BAD(c.on[0] = SET(4, 1, 0x15));          /* PA stage in the TX-on program */
    BAD(c.on[0] = SET(5, 1, 0));
    BAD(c.on[0] = SET(4, 2, 1));
    BAD(c.on[2] = LOAD(3));
    BAD(c.on[0] = SET(0, 1, 2) & ~1u);       /* incomplete mask */
    BAD(c.on[0] |= 1u << 24);
    BAD(c.on_count = 0);
    BAD(c.on_count = PHY_TX_ON_WORDS + 1);
    BAD(c.off[0] = SET(0, 1, 1));
    BAD(c.off[1] = SET(1, 2, 0));            /* baseband stays powered */
    BAD(c.off_count = 1);
    BAD(c.off_count = PHY_TX_OFF_WORDS + 1);
    BAD(c.pa_on[1] = SET(5, 1, 0x7f));       /* fixed PA code */
    BAD(c.pa_on[1] = SET(5, 1, 0));          /* code never loaded */
    BAD(c.pa_on[0] = SET(4, 1, 0x80));
    BAD(c.pa_on_count = PHY_TX_PA_ON_WORDS + 1);
    BAD(c.pa_off[0] = SET(5, 1, 1));
    BAD(c.pa_off[1] = SET(5, 1, 0));         /* block 4 stays on */
    BAD(c.pa_off_count = 1);

    fresh();
    phy.started = false;
    CHECK_EQ(phy_tx_open(&tx, &phy, &CAL, GAIN, &EVIDENCE), PHY_TX_REFUSED);
    CHECK_EQ(phy_tx_release(&tx), PHY_TX_REFUSED);
    CHECK_EQ(phy_tx_open(&tx, NULL, &CAL, GAIN, &EVIDENCE), PHY_TX_REFUSED);
    /* A gain memory laid out in another way. */
    fresh();
    *slot(FE) = 0x06428040u;
    CHECK_EQ(phy_tx_open(&tx, &phy, &CAL, GAIN, &EVIDENCE), PHY_TX_REFUSED);
    CLEAN();
    /* A write that did not land, and a test tone left on. */
    fresh();
    m.cap_lost = true;
    CHECK_EQ(phy_tx_open(&tx, &phy, &CAL, GAIN, &EVIDENCE), PHY_CAL_FAILED);
    CHECK_EQ(phy_tx_release(&tx), PHY_TX_REFUSED);
    CLEAN();
    fresh();
    *slot(FE + 0x040) = 1u << 18;
    CHECK_EQ(phy_tx_open(&tx, &phy, &CAL, GAIN, &EVIDENCE), PHY_CAL_FAILED);
    CLEAN();
}

static bool vouches(void)
{
    return phy_tx_power(&tx, 6, 0) != PHY_TX_NO_POWER;
}

static void refuse_evidence(const phy_tx_evidence_t *e, int line)
{
    if (open_with(e) != PHY_OK || phy_tx_release(&tx) != PHY_TX_REFUSED || vouches()) {
        printf("line %d: evidence accepted\n", line);
        test_failures++;
    }
    clean(line);
}

static void test_evidence(void)
{
    refuse_evidence(NULL, __LINE__);
    phy_tx_evidence_t e;
#define WEAK(change) do { e = EVIDENCE; change; refuse_evidence(&e, __LINE__); } while (0)
    WEAK(e.basis = PHY_TX_UNPROVEN);
    WEAK(e.basis = (phy_tx_basis_t)4);
    WEAK(e.margin = PHY_TX_RECEIVER_MARGIN - 1);
    WEAK((e.basis = PHY_TX_BY_DETECTOR, e.margin = PHY_TX_DETECTOR_MARGIN - 1));
    WEAK(e.gain.pa = 0x08);
    WEAK(e.gain.digital = -7);
    WEAK(e.channels = 1u << 11);
    WEAK(e.tsens_raw = 117 - 35); /* 15.3 degrees C */
    WEAK(e.tsens_raw = 117 + 35);
    WEAK(e.tsens_raw = 0);
    WEAK(e.measured = PHY_TX_CEILING - 60 + 1);
    WEAK(e.measured = PHY_TX_FLOOR - 1);

    /* Against a reference firmware: a smaller margin, but more to show. */
    phy_tx_evidence_t against = EVIDENCE;
    against.basis = PHY_TX_BY_SUBSTITUTION;
    against.measured = 8, against.margin = 24;
    against.same_setup = true;
    against.references = 2, against.positions = 3, against.frames = 60;
    CHECK_EQ(open_with(&against), PHY_OK);
    CHECK_EQ(phy_tx_release(&tx), PHY_OK);
    CHECK_EQ(phy_tx_power(&tx, 6, 0), 32);
#define SHORT(change) do { e = against; change; refuse_evidence(&e, __LINE__); } while (0)
    SHORT(e.margin = 23);
    SHORT(e.measured = 9);
    SHORT(e.same_setup = false);
    SHORT(e.references = 1);
    SHORT(e.positions = 2);
    SHORT(e.frames = 59);
    SHORT(e.basis = PHY_TX_BY_RECEIVER); /* that needs more margin */

    /* Measured with another tuning or another program. */
    phy_tx_cal_t c;
#define OTHER(change) do { c = CAL; change; e = EVIDENCE; e.setting = phy_tx_setting(&c); \
                           refuse_evidence(&e, __LINE__); } while (0)
    OTHER(c.cap[0]++);
    OTHER(c.cap[1]++);
    OTHER(c.on[1] = SET(1, 1, 0x34));
    OTHER(c.on_count--);
    OTHER(c.off[0] ^= 1u << 9);
    OTHER(c.pa_on[0] = SET(4, 1, 0x14));
    OTHER(c.pa_off[0] ^= 1u << 9);

    e = EVIDENCE;
    e.measured = PHY_TX_CEILING - 60;
    CHECK_EQ(open_with(&e), PHY_OK);
    CHECK_EQ(phy_tx_release(&tx), PHY_OK);
    CHECK_EQ(phy_tx_power(&tx, 6, 0), PHY_TX_CEILING);
}

/* The bound for a board that is not the measured one, over the temperature. */
static void test_other_board(void)
{
    static const struct { int raw, grown; } AT[] = {
        {115, 0}, {115 + 34, 0}, {115 - 34, 0},            /* 14.9 degrees C */
        {115 + 35, 4}, {115 - 35, 4},                      /* 15.3 */
        {115 + 57, 4}, {115 + 58, 8}, {115 - 57, 4}, {115 - 58, 8}, /* 25.0 and 25.4 */
        {115 + 79, 8}, {115 + 80, 8}, {115 + 81, 12},      /* 34.6, 35.0, 35.5 */
        {255, 20}, {1, 16},                                /* 61.4 and 50.0 */
    };
    phy_tx_evidence_t e = EVIDENCE;
    e.this_board = false;
    e.measured = -80;
    for (unsigned i = 0; i < sizeof AT / sizeof *AT; i++) {
        CHECK_EQ(open_with(&e), PHY_OK);
        CHECK_EQ(phy_tx_release(&tx), PHY_OK);
        phy.tsens_raw = (uint8_t)AT[i].raw;
        CHECK_EQ(phy_tx_power(&tx, 6, 0), -80 + 60 + 24 + AT[i].grown);
    }
    /* Up to the ceiling, spread and slope included, and no further. */
    e.measured = PHY_TX_CEILING - 60 - 24 - 8;
    for (unsigned i = 0; i < sizeof AT / sizeof *AT; i++) {
        CHECK_EQ(open_with(&e), PHY_OK);
        CHECK_EQ(phy_tx_release(&tx), PHY_OK);
        phy.tsens_raw = (uint8_t)AT[i].raw;
        CHECK_EQ(phy_tx_power(&tx, 6, 0),
                 AT[i].grown > 8 ? PHY_TX_NO_POWER : PHY_TX_CEILING - 8 + AT[i].grown);
    }
    e.measured += 8;
    CHECK_EQ(open_with(&e), PHY_OK);
    CHECK_EQ(phy_tx_release(&tx), PHY_OK);
    CHECK_EQ(phy_tx_power(&tx, 6, 0), PHY_TX_CEILING);
    phy.tsens_raw = 0;                     /* no reading */
    CHECK_EQ(phy_tx_power(&tx, 6, 0), PHY_TX_NO_POWER);
    e.measured++;
    refuse_evidence(&e, __LINE__);
}

static void released(void)
{
    CHECK_EQ(open_with(&EVIDENCE), PHY_OK);
    CHECK(!vouches()); /* not before the release */
    CHECK_EQ(phy_tx_release(&tx), PHY_OK);
    CHECK_EQ(*slot(FORCE) >> 10 & 3, 0);
    CHECK_EQ(*slot(MODE) & 0x14, 0x14);
    CHECK(vouches());
}

static void test_hook(void)
{
    released();
    CHECK_EQ(m.forbidden, 0);
    CHECK_EQ(m.loose, 0);
    unsigned reads = m.reads;
    CHECK_EQ(phy_tx_power(&tx, 6, 0x0), 10); /* -50 + 60 */
    CHECK_EQ(phy_tx_power(&tx, 6, 0xb), 10);
    for (unsigned rate = 0; rate < 20; rate++)
        CHECK_EQ(phy_tx_power(&tx, 6, rate) == 10, rate < 4 || (rate >= 8 && rate < 16));
    for (unsigned channel = 0; channel < 40; channel++)
        CHECK_EQ(phy_tx_power(&tx, channel, 0) == 10, channel == 6);
    CHECK_EQ(phy_tx_power(NULL, 6, 0), PHY_TX_NO_POWER);
    CHECK_EQ(m.reads, reads);

    /* Raw 0 is no reading, also where the drift alone would let it pass. */
    phy_tx_evidence_t cold = EVIDENCE;
    for (unsigned i = 0; i < 3; i++) {
        cold.tsens_raw = i == 1 ? 0 : 20;
        CHECK_EQ(open_with(&cold), PHY_OK);
        phy.tsens_raw = i == 2 ? 0 : 20;
        CHECK_EQ(phy_tx_release(&tx), i ? PHY_TX_REFUSED : PHY_OK);
        CHECK_EQ(vouches(), i == 0);
    }
    released();

    /* It goes stale by itself. */
    phy.temperature_x10 = 900; /* only the raw value counts: it has no offset of a chip */
    CHECK_EQ(phy_tx_power(&tx, 6, 0), 10);
    phy.tsens_raw = 115 + 34;
    CHECK_EQ(phy_tx_power(&tx, 6, 0), 10);
    phy.tsens_raw = 115 + 35;
    CHECK(!vouches());
    released();
    phy.tsens_raw = 0; /* the sensor stopped answering */
    CHECK(!vouches());
    released();
    phy.channel = 11; /* retuned behind its back */
    CHECK_EQ(phy_tx_power(&tx, 11, 0), PHY_TX_NO_POWER);
    CHECK_EQ(phy_tx_power(&tx, 6, 0), PHY_TX_NO_POWER);
    released();
    m.tuning = true;
    CHECK_EQ(phy_tune(&phy, 6), PHY_OK); /* the same channel, but not held */
    CHECK(!vouches());
    released();
    phy.started = false; /* phy_stop */
    CHECK(!vouches());
    released();
    phy_config_t config = phy.config;
    m.tuning = true;
    CHECK_EQ(phy_start(&phy, &config, 6), PHY_TIMEOUT);
    phy.started = true, phy.channel = 6, phy.tsens_raw = 117;
    CHECK(!vouches());
    CHECK_EQ(phy_tx_release(&tx), PHY_TX_REFUSED);
    released();
    static phy_tx_t other;
    CHECK_EQ(phy_tx_open(&other, &phy, &CAL, GAIN, NULL), PHY_OK);
    CHECK(!vouches());
    CLEAN();
}

/* A register changed between set-up and release. */
static void test_release_checks(void)
{
    static const uint32_t REG[] = {FE, FE + 0x014, FE + 0x024, FE + 0x030, FE + 0x040, FE + 0x07C,
                                   FE + 0x0E4, FE + 0x0E8, MODE, FORCE};
    static const uint32_t FLIP[] = {1u << 20, 4, 4u << 24, 1, 1u << 18, 1, 1, 1, 4, 1u << 11};
    for (unsigned i = 0; i < sizeof REG / sizeof *REG; i++) {
        CHECK_EQ(open_with(&EVIDENCE), PHY_OK);
        *slot(REG[i]) ^= FLIP[i];
        CHECK_EQ(phy_tx_release(&tx), PHY_CAL_FAILED);
        CHECK(!vouches());
        CLEAN();
    }
    CHECK_EQ(open_with(&EVIDENCE), PHY_OK);
    m.line51 = 1;
    CHECK_EQ(phy_tx_release(&tx), PHY_CAL_FAILED);
    CLEAN();
}

static void test_off(void)
{
    released();
    CHECK_EQ(phy_tx_off(&tx), PHY_OK);
    CHECK(!vouches());
    CHECK_EQ(m.commands, 0);
    CLEAN();
    CHECK_EQ(phy_tx_release(&tx), PHY_OK); /* the set-up is still good */

    /* Each line alone, left on by the sequencer. */
    for (unsigned i = 0; i < 3; i++) {
        released();
        *(i == 0 ? &m.line41 : i == 1 ? &m.line51 : &m.line42) = 0x7f;
        CHECK_EQ(phy_tx_off(&tx), PHY_OK);
        CHECK_EQ(m.commands, 3);
        CHECK(!cut());
        CHECK(*slot(MODE) >> 27 & 1); /* back in work mode */
        CHECK(!(*slot(COMMAND) & 3));
        CLEAN();
        CHECK_EQ(phy_tx_release(&tx), PHY_TX_REFUSED);
    }

    /* Lines that do not follow: the power goes. */
    released();
    m.line51 = 0x7f;
    m.stuck = true;
    CHECK_EQ(phy_tx_off(&tx), PHY_TX_NOT_OFF);
    CHECK(cut());
    CHECK(tx.cut);
    CHECK(!phy.started);
    CHECK(!vouches());
    CHECK_EQ(phy_tx_off(&tx), PHY_TX_NOT_OFF);
    CHECK_EQ(phy_tx_release(&tx), PHY_TX_REFUSED);
    CHECK_EQ(phy_tx_tune(&tx, 6), PHY_TX_NOT_OFF);
    CHECK_EQ(phy_tx_open(&tx, &phy, &CAL, GAIN, &EVIDENCE), PHY_TX_REFUSED);
    CLEAN(); /* and nothing touched the front end afterwards */

    memset(&tx, 0, sizeof tx);
    CHECK_EQ(phy_tx_off(&tx), PHY_TX_NOT_OFF);
    CHECK_EQ(phy_tx_release(&tx), PHY_TX_REFUSED);

    /* Lines on when the set-up starts. */
    fresh();
    m.line41 = 0x7f;
    CHECK_EQ(phy_tx_open(&tx, &phy, &CAL, GAIN, NULL), PHY_OK);
    CLEAN();
}

/* Every handshake hangs from poll n on, for each n. */
static void test_hangs(void)
{
    for (unsigned dirty = 0; dirty < 2; dirty++) {
        unsigned polls = 0;
        for (unsigned n = 0; n <= polls; n++) {
            fresh();
            m.hang_from = n ? n - 1 : NEVER; /* first a run without a hang */
            m.line51 = dirty ? 0x7f : 0;
            phy_status_t s = phy_tx_open(&tx, &phy, &CAL, GAIN, &EVIDENCE);
            if (!n) {
                polls = m.polls;
                CHECK_EQ(s, PHY_OK);
                CHECK(polls >= 4);
            } else {
                CHECK(s == PHY_TIMEOUT || s == PHY_TX_NOT_OFF);
                CHECK(phy_tx_release(&tx) != PHY_OK);
                CHECK(!vouches());
            }
            CLEAN();
        }
    }
    for (unsigned n = 0; n < 3; n++) {
        released();
        m.line41 = m.line51 = m.line42 = 0x7f;
        m.hang_from = m.polls + n;
        CHECK_EQ(phy_tx_off(&tx), PHY_TX_NOT_OFF);
        CHECK(cut());
        CLEAN();
    }
}

static void test_tune(void)
{
    released();
    m.tuning = true;
    CHECK_EQ(phy_tx_tune(&tx, 11), PHY_OK);
    CHECK_EQ(m.loose, 0); /* held off during the whole retune */
    CHECK_EQ(phy_tx_power(&tx, 11, 0), 10);
    CHECK_EQ(phy_tx_power(&tx, 6, 0), PHY_TX_NO_POWER);
    CHECK_EQ(phy_tx_tune(&tx, 1), PHY_TX_REFUSED); /* tuned, no evidence */
    CHECK_EQ(phy.channel, 1);
    CHECK_EQ(phy_tx_power(&tx, 1, 0), PHY_TX_NO_POWER);
    CLEAN();
    CHECK_EQ(phy_tx_tune(&tx, 6), PHY_OK); /* it was not released: stays off */
    CHECK(!vouches());
    CLEAN();
    /* A tune for Bluetooth ends the vouching for good. */
    released();
    m.tuning = true;
    phy_tune_mhz(&phy, 2440);
    CHECK(!phy.tx);
    phy.channel = 6;
    CHECK(!vouches());
    released();
    m.tuning = true;
    CHECK_EQ(phy_tx_tune(&tx, 14), PHY_BAD_CHANNEL);
    CHECK(!vouches());
    CLEAN();
    released();
    m.tuning = true;
    m.hang_from = m.polls + 5;
    CHECK_EQ(phy_tx_tune(&tx, 11), PHY_TIMEOUT);
    CHECK(!vouches());
    CLEAN();
}

#ifdef PHY_TX_DATA
/* All empty and refused, or complete and within the ceiling at a board of
 * unknown spread. Half filled in is neither. */
int main(void)
{
    const phy_tx_data_t *d = &phy_tx_data;
    fresh();
    phy.tsens_raw = d->evidence.tsens_raw;
    phy_status_t opened = phy_tx_open(&tx, &phy, &d->cal, d->gain, &d->evidence);
    if (d->evidence.basis == PHY_TX_UNPROVEN) {
        static const phy_tx_cal_t none;
        CHECK_EQ(opened, PHY_TX_REFUSED);
        CHECK_EQ(phy_tx_setting(&d->cal), phy_tx_setting(&none));
        CHECK_EQ(d->evidence.channels, 0);
        CHECK_EQ(d->evidence.setting, 0);
    } else {
        CHECK_EQ(opened, PHY_OK);
        CHECK_EQ(d->evidence.setting, phy_tx_setting(&d->cal));
        CHECK(!d->evidence.this_board);
        CHECK_EQ(d->evidence.channels, 0x3ffe); /* a search and a join use all 13 */
    }
    for (unsigned c = 1; c <= PHY_CHANNELS; c++) {
        phy.channel = c;
        bool may = d->evidence.basis != PHY_TX_UNPROVEN;
        CHECK_EQ(phy_tx_release(&tx) == PHY_OK, may);
        CHECK_EQ(phy_tx_power(&tx, c, 0) != PHY_TX_NO_POWER, may);
        CHECK(phy_tx_power(&tx, c, 0) <= PHY_TX_CEILING);
        CHECK_EQ(phy_tx_off(&tx), PHY_OK);
    }
    CLEAN();
    TEST_END();
}
#else
int main(void)
{
    EVIDENCE.setting = phy_tx_setting(&CAL);
    test_open();
    test_inputs();
    test_evidence();
    test_other_board();
    test_hook();
    test_release_checks();
    test_off();
    test_hangs();
    test_tune();
    TEST_END();
}
#endif
