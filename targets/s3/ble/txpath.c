/* See txpath.h. Registers and their evidence: ../radio/notes/phy.md, "Transmit
 * path". */
#include "txpath.h"
#if S3_BLE_TX
#include "../radio/phy/analog.h"

enum {
    FE = 0x60006000u,
    FE_BASE = FE + 0x000,       /* 25:18 gain memory index of the first TX entry */
    TX_BASE = 0xA0,             /* Wi-Fi's 16, then Bluetooth's from 0xB0 */
    DIGITAL_GAIN = FE + 0x014,  /* one signed byte for each of Bluetooth's entries */
    DIGITAL_WORDS = 4,
    TONE = FE + 0x040,
    TONE_ON = 1u << 18,
    RANGE_ON_OFF = FE + 0x0E4,
    RANGE_PA = FE + 0x0E8,
    STEPS = FE + 0x10C,         /* cleared to keep the PA closed */
    STEPS_PA = 1u << 2 | 1u << 4,
    FORCE = FE + 0x110,         /* 11:10 transmitter: 0 automatic, 2 off */
    FORCE_TX = 3u << 10,
    FORCE_OFF = 2u << 10,
    LINES_4 = FE + 0x120,       /* 8:0 */
    LINES_5 = FE + 0x124,       /* 17:0 */
};

static uint32_t rd(const phy_t *phy, uint32_t address)
{
    return analog_mmio_read(&(analog_t){.io = phy->config.io, .context = phy->config.context}, address);
}

static void field(const phy_t *phy, uint32_t address, uint32_t mask, uint32_t value)
{
    analog_mmio_write(&(analog_t){.io = phy->config.io, .context = phy->config.context}, address,
                      (rd(phy, address) & ~mask) | value);
}

bool ble_tx_cut(const ble_tx_t *t)
{
    return t->path.cut;
}

void ble_tx_hold(ble_tx_t *t, phy_t *phy)
{
    t->released = false;
    if (t->path.cut)
        return;
    field(phy, FORCE, FORCE_TX, FORCE_OFF);
    field(phy, STEPS, STEPS_PA, 0);
}

static bool held(const phy_t *phy)
{
    return (rd(phy, FORCE) & FORCE_TX) == FORCE_OFF && !(rd(phy, STEPS) & STEPS_PA);
}

/* What the set-up wrote and can be read is still there, and nothing sends. */
static bool intact(const ble_tx_t *t, const phy_t *phy)
{
    for (unsigned i = 0; i < DIGITAL_WORDS; ++i)
        if (rd(phy, DIGITAL_GAIN + 4 * i) != (uint8_t)t->path.gain.digital * 0x01010101u)
            return false;
    return (rd(phy, FE_BASE) >> 18 & 0xFFu) == TX_BASE && !(rd(phy, TONE) & TONE_ON) &&
           rd(phy, RANGE_ON_OFF) == t->path.range[0] && rd(phy, RANGE_PA) == t->path.range[1] &&
           !(rd(phy, LINES_4) & 0x1FFu) && !(rd(phy, LINES_5) & 0x3FFFFu) && held(phy);
}

static bool all_bound(const ble_tx_t *t, const ble_tx_data_t *d)
{
    for (unsigned mhz = BLE_TX_LOW; mhz <= BLE_TX_HIGH; mhz += 2)
        if (ble_tx_bound(d, mhz, d->gain, t->tsens_raw) == BLE_PERIPHERAL_NO_POWER)
            return false;
    return true;
}

bool ble_tx_open(ble_tx_t *t, phy_t *phy, const ble_tx_data_t *d)
{
    *t = (ble_tx_t){0};
    ble_tx_hold(t, phy);
    return ble_tx_complete(d) && phy_tx_open(&t->path, phy, &d->cal, d->level, &d->evidence) == PHY_OK;
}

bool ble_tx_release(ble_tx_t *t, phy_t *phy, const ble_tx_data_t *d)
{
    if (t->path.cut)
        return false;
    ble_tx_hold(t, phy);
    t->tsens_raw = phy->tsens_raw;
    /* The data may be another than at the set-up, or the set-up may have failed. */
    if (t->path.phy != phy || !phy->started || !ble_tx_complete(d) || t->path.setting != d->evidence.setting ||
        t->path.gain.pa != d->level.pa || t->path.gain.digital != d->level.digital || !all_bound(t, d) ||
        !intact(t, phy))
        return false;
    field(phy, STEPS, STEPS_PA, STEPS_PA);
    field(phy, FORCE, FORCE_TX, 0);
    if ((rd(phy, STEPS) & STEPS_PA) != STEPS_PA || rd(phy, FORCE) & FORCE_TX) {
        ble_tx_hold(t, phy);
        return false;
    }
    t->released = true;
    return true;
}

bool ble_tx_close(ble_tx_t *t, phy_t *phy)
{
    ble_tx_hold(t, phy);
    if (t->path.phy && !t->path.cut)
        phy_tx_off(&t->path);
    return !t->path.cut;
}

bool ble_tx_warm(ble_tx_t *t, phy_t *phy, const ble_tx_data_t *d)
{
    phy_temperature(phy);
    t->tsens_raw = phy->tsens_raw;
    if (t->released && all_bound(t, d))
        return true;
    ble_tx_hold(t, phy);
    return false;
}

int ble_tx_power(const ble_tx_t *t, const ble_tx_data_t *d, unsigned mhz, unsigned gain)
{
    return t->released ? ble_tx_bound(d, mhz, gain, t->tsens_raw) : BLE_PERIPHERAL_NO_POWER;
}
#endif
