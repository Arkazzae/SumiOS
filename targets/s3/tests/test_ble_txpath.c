/* Bluetooth's hold and release of the transmitter, ble/txpath.c, with the real
 * set-up of the PHY, radio/phy/txpower.c, on a register model. The sequencer
 * words, the tuning and every power here are made up.
 *
 * The model counts a write outside the list, a change of the path while the
 * transmitter is not held, and any access after its power was cut. */
#include "test.h"
#include "../ble/txpath.h"
#include "../ble/silence.h"
#include "../radio/phy/analog.h"
#include <string.h>

enum {
    FE = 0x60006000u, FORCE = FE + 0x110, STEPS = FE + 0x10C, COMMAND = FE + 0x104,
    LINES_4 = FE + 0x120, LINES_5 = FE + 0x124, MEMORY = FE + 0x0C8, WORD = FE + 0x0CC,
    PWC = 0x60008090u, ISO = 0x60008094u,
};

static struct {
    uint32_t fe[0x80], other[8], gain[256][2];
    uint8_t analog[8];
    unsigned line41, line51, line42, writes, forbidden, loose;
    uint32_t lost;              /* writes to this register do not land */
    bool stuck;                 /* the lines ignore commands */
    uint8_t sensor;
} m;

static uint32_t *slot(uint32_t a)
{
    static const uint32_t OTHER[] = {PWC, ISO, ANALOG_HOST0, ANALOG_HOST1, ANALOG_GATE, ANALOG_ENABLE};
    if (a >= FE && a < FE + 0x200)
        return &m.fe[(a - FE) / 4];
    for (unsigned i = 0; i < 6; ++i)
        if (a == OTHER[i])
            return &m.other[i];
    ++m.forbidden;
    return &m.other[7];
}

static bool cut(void) { return *slot(PWC) >> 17 & 1; }
static bool held(void) { return (*slot(FORCE) >> 10 & 3) == 2 && !(*slot(STEPS) & 0x14); }

static uint32_t rd(void *context, uint32_t a)
{
    (void)context;
    m.forbidden += cut() && a >= FE && a < FE + 0x200;
    if (a == LINES_4)
        return m.line41;
    if (a == LINES_5)
        return m.line51 | m.line42 << 9;
    return *slot(a);
}

static void wr(void *context, uint32_t a, uint32_t v)
{
    (void)context;
    ++m.writes;
    m.forbidden += cut() && a >= FE && a < FE + 0x200;
    m.loose += !held() && a != FORCE && a != STEPS;
    if (a == FORCE)
        m.forbidden += (v >> 10 & 3) == 1 || (v >> 10 & 3) == 3 || (v ^ *slot(a)) & ~(3u << 10);
    if (a == m.lost)
        return;
    if (a == COMMAND && v & 2 && !(*slot(a) & 2) && !m.stuck) {
        m.forbidden += (v >> 6 & 0x1ff) != 0;
        unsigned block = v >> 2 & 7, reg = v >> 15 & 3;
        *(block == 5 ? &m.line51 : reg == 1 ? &m.line41 : &m.line42) = 0;
    }
    if (a == MEMORY && v & 1u << 16)
        m.gain[v >> 8 & 0xff][v & 0xf0 ? 1 : 0] = *slot(WORD);
    if ((a == ANALOG_HOST0 || a == ANALOG_HOST1)) {
        unsigned reg = v >> 8 & 7;
        if (v & ANALOG_WRITE)
            m.analog[reg] = (uint8_t)(v >> 16);
        else
            v = (v & 0xffffu) | (uint32_t)m.analog[reg] << 16;
        v &= ~(uint32_t)ANALOG_BUSY;
    }
    *slot(a) = v;
}

static void wait_us(void *context, unsigned us) { (void)context, (void)us; }
static const phy_io_t IO = {rd, wr, wait_us};

phy_status_t phy_temperature(phy_t *phy)
{
    phy->tsens_raw = m.sensor;
    return m.sensor ? PHY_OK : PHY_TIMEOUT;
}
phy_status_t phy_tune(phy_t *phy, unsigned channel) { (void)phy, (void)channel; return PHY_BAD_CHANNEL; }

#define SET(block, reg, value) ((block) << 20 | (reg) << 18 | (uint32_t)(value) << 9 | 0x1ffu)
#define LOAD(what) (0xF00000u | (what) << 16)

static phy_t phy;
static ble_tx_t tx;
static ble_tx_data_t good;

static void fresh(void)
{
    memset(&m, 0, sizeof m);
    *slot(FE) = 0x06828040u;
    *slot(STEPS) = 0x7fffdfffu;
    *slot(FORCE) = 0x01000050u; /* automatic, as after a reset */
    phy = (phy_t){.config = {.io = &IO}, .tsens_raw = 117, .started = true};
    m.sensor = 117;
    memset(&tx, 0xee, sizeof tx);
    tx.path.cut = false;
    good = (ble_tx_data_t){
        .timing = {{0x080, 0xff, 0x11}}, .timing_count = 1, .gain = 5,
        .cal = {.on = {SET(0, 1, 2), SET(1, 1, 0x33), LOAD(0)}, .on_count = 3,
                .off = {SET(0, 1, 0), SET(1, 1, 0)}, .off_count = 2,
                .pa_on = {SET(4, 1, 0x15), LOAD(3)}, .pa_on_count = 2,
                .pa_off = {SET(5, 1, 0), SET(4, 1, 0)}, .pa_off_count = 2, .cap = {0x2a, 0x35}},
        .level = {.pa = 9, .digital = -6},
        .evidence = {.basis = PHY_TX_BY_DETECTOR, .gain = {.pa = 9, .digital = -6}, .margin = 24, .tsens_raw = 115},
        .point = {{2402, -24}, {2426, -20}, {2440, -28}, {2480, -40}}, .points = 4,
    };
    good.evidence.setting = phy_tx_setting(&good.cal);
}

/* So weak that no temperature takes it over the ceiling. */
static void faint(void)
{
    for (unsigned i = 0; i < good.points; ++i)
        good.point[i].measured = PHY_TX_FLOOR;
}

static void substituted(void)
{
    good.evidence.basis = PHY_TX_BY_SUBSTITUTION;
    good.evidence.same_setup = true, good.evidence.references = PHY_TX_REFERENCES;
    good.evidence.positions = PHY_TX_POSITIONS, good.evidence.frames = PHY_TX_FRAMES;
}

static bool up(void)
{
    return ble_tx_open(&tx, &phy, &good) && ble_tx_release(&tx, &phy, &good);
}

static int power(unsigned mhz) { return ble_tx_power(&tx, &good, mhz, 5); }

static void quiet(int line)
{
    if (m.forbidden || m.loose || !(cut() || held()) || tx.released || power(2402) != BLE_PERIPHERAL_NO_POWER) {
        printf("line %d: forbidden %u, loose %u, held %d, released %d\n", line, m.forbidden, m.loose, held(), tx.released);
        ++test_failures;
    }
}
#define QUIET() quiet(__LINE__)

static void test_release(void)
{
    fresh();
    CHECK(ble_tx_open(&tx, &phy, &good));
    QUIET();
    for (unsigned i = 0xB0; i < 0xC0; ++i) /* whichever entry the core picks */
        CHECK(m.gain[i][1] >> 10 == (0x100u << 7 | 9u) && m.gain[i][0]);
    CHECK(ble_tx_release(&tx, &phy, &good));
    CHECK(!held() && !(*slot(FORCE) >> 10 & 3) && (*slot(STEPS) & 0x14) == 0x14 && !m.forbidden && !m.loose);
    /* measured + margin 24 + spread 24, and the higher neighbour in between */
    CHECK_EQ(power(2402), 24);
    CHECK_EQ(power(2404), 28);
    CHECK_EQ(power(2430), 28);
    CHECK_EQ(power(2478), 20);
    CHECK_EQ(power(2480), 8);
    CHECK_EQ(power(2400), BLE_PERIPHERAL_NO_POWER);
    CHECK_EQ(power(2482), BLE_PERIPHERAL_NO_POWER);
    CHECK_EQ(ble_tx_power(&tx, &good, 2402, 6), BLE_PERIPHERAL_NO_POWER);
    unsigned before = m.writes;
    ble_tx_hold(&tx, &phy);
    CHECK_EQ(m.writes, before + 2);
    QUIET();
    CHECK(ble_tx_release(&tx, &phy, &good)); /* again, as after a second fill */
    CHECK(ble_tx_close(&tx, &phy));
    QUIET();
}

/* The empty block of the product, and data that does not belong together. */
static void test_refused(void)
{
    fresh();
    CHECK(!ble_tx_complete(&ble_tx_data));
    CHECK(!ble_tx_open(&tx, &phy, &ble_tx_data) && !ble_tx_release(&tx, &phy, &ble_tx_data));
    CHECK(!m.gain[0xB0][1]);
    QUIET();
#define BAD(change) do { \
        fresh(); change; \
        if (ble_tx_complete(&good) || up()) { printf("line %d: accepted\n", __LINE__); ++test_failures; } \
        CHECK(!m.gain[0xB0][1]); \
        QUIET(); \
    } while (0)
    BAD(good.timing_count = 0);
    BAD(good.timing_count = BLE_TX_WORDS + 1);
    BAD(good.points = 3);
    BAD(good.points = BLE_TX_POINTS + 1);
    BAD(good.point[0].mhz = 2404);
    BAD(good.point[1].mhz = 2428);
    BAD(good.point[3].mhz = 2478);
    BAD(good.point[2].mhz = 2426);
    BAD(good.point[1].mhz = 2440; good.point[2].mhz = 2426);
    BAD(good.point[1].measured = BLE_PERIPHERAL_CEILING - 47);
    BAD(good.point[1].measured = PHY_TX_FLOOR - 1);
    BAD(good.evidence.basis = PHY_TX_UNPROVEN);
    BAD(good.evidence.margin = 23);
    BAD(good.evidence.basis = PHY_TX_BY_RECEIVER);
    BAD(good.evidence.basis = PHY_TX_BY_SUBSTITUTION);
    BAD(good.evidence.tsens_raw = 0);
    BAD(faint(); good.evidence.tsens_raw = 0);
    CHECK_EQ(ble_tx_bound(&good, 2402, 5, 117), BLE_PERIPHERAL_NO_POWER);
#define FEW(change) BAD(substituted(); change)
    FEW(good.evidence.same_setup = false);
    FEW(good.evidence.references--);
    FEW(good.evidence.positions--);
    FEW(good.evidence.frames--);
    FEW(good.evidence.margin--);
    BAD(good.evidence.gain.pa = 8);
    BAD(good.evidence.gain.digital = -5);
    BAD(good.cal.cap[0]++);
    BAD(good.cal.on[1] ^= 1u << 9);
    fresh();
    substituted();
    CHECK(up());
    fresh();
    good.point[1].measured = BLE_PERIPHERAL_CEILING - 48;
    CHECK(up());
}

/* Between the set-up and the release something changed, or a write is lost. */
static void test_changed(void)
{
#define CHANGED(change) do { \
        fresh(); CHECK(ble_tx_open(&tx, &phy, &good)); change; \
        if (ble_tx_release(&tx, &phy, &good)) { printf("line %d: released\n", __LINE__); ++test_failures; } \
        QUIET(); \
    } while (0)
    for (unsigned i = 0; i < 4; ++i)
        CHANGED(m.fe[0x014 / 4 + i] ^= 1u << 8 * i);
    CHANGED(*slot(FE) ^= 1u << 18);
    CHANGED(*slot(FE + 0x040) |= 1u << 18);
    CHANGED(*slot(FE + 0x0E4) ^= 1);
    CHANGED(*slot(FE + 0x0E8) ^= 1);
    CHANGED(m.line41 = 1);
    CHANGED(m.line51 = 1);
    CHANGED(m.line42 = 1);
    CHANGED(phy.started = false);
    CHANGED(phy.tsens_raw = 0);
    CHANGED(phy.tsens_raw = 200);
    CHANGED(faint(); phy.tsens_raw = 0);
    CHANGED(good.cal.cap[0]++; good.evidence.setting = phy_tx_setting(&good.cal));
    CHANGED(good.level.digital = good.evidence.gain.digital = -8);
    CHANGED(good.points = 0);
    CHANGED(m.lost = STEPS);
    fresh();
    CHECK(ble_tx_open(&tx, &phy, &good));
    m.lost = FORCE;
    CHECK(!ble_tx_release(&tx, &phy, &good) && !tx.released && (*slot(FORCE) >> 10 & 3) == 2);
    /* Never set up. */
    fresh();
    ble_tx_hold(&tx, &phy);
    tx = (ble_tx_t){0};
    CHECK(!ble_tx_release(&tx, &phy, &good));
    QUIET();
}

static void test_warm(void)
{
    fresh();
    CHECK(up());
    m.sensor = 115 + 34; /* 14.9 degrees */
    CHECK(ble_tx_warm(&tx, &phy, &good) && power(2426) == 28);
    m.sensor = 115 + 35; /* 15.3 */
    CHECK(ble_tx_warm(&tx, &phy, &good) && power(2426) == 32);
    m.sensor = 115 - 35;
    CHECK(ble_tx_warm(&tx, &phy, &good) && power(2426) == 32);
    m.sensor = 115 + 60; /* 26.3: 6 dBm would be 9 */
    CHECK(!ble_tx_warm(&tx, &phy, &good));
    QUIET();
    m.sensor = 117; /* held stays held */
    CHECK(!ble_tx_warm(&tx, &phy, &good));
    QUIET();
    fresh();
    CHECK(up());
    m.sensor = 0;
    CHECK(!ble_tx_warm(&tx, &phy, &good));
    QUIET();
}

/* A line that stays up: by hand, and if that does not help without power. */
static void test_close(void)
{
    fresh();
    CHECK(up());
    m.line51 = 9;
    CHECK(ble_tx_close(&tx, &phy) && !m.line51 && !cut());
    QUIET();
    fresh();
    CHECK(up());
    m.line51 = 9;
    m.stuck = true;
    CHECK(!ble_tx_close(&tx, &phy) && cut() && ble_tx_cut(&tx));
    QUIET();
    ble_tx_hold(&tx, &phy);
    CHECK(!ble_tx_close(&tx, &phy) && !ble_tx_release(&tx, &phy, &good));
    QUIET(); /* nothing went to the front end without power */
    fresh();
    m.line41 = 3;
    m.stuck = true;
    CHECK(!ble_tx_open(&tx, &phy, &good) && cut());
    QUIET();
}

static void test_silence(void)
{
    uint32_t syscon[16];
    for (unsigned i = 0; i < 16; ++i)
        syscon[i] = 0x10000004u;
    s3_ble_silence(syscon);
    for (unsigned i = 0; i < 16; ++i)
        CHECK_EQ(syscon[i], i == 6 ? 0x10003E0Cu : 0x10000004u);
}

int main(void)
{
    test_release();
    test_refused();
    test_changed();
    test_warm();
    test_close();
    test_silence();
    TEST_END();
}
