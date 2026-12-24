/* The measured data of Bluetooth's transmit side. **It is empty.** So
 * ble_tx_complete() says no, and s3_ble_radio_start() refuses before it has
 * touched a register.
 *
 * Fill it in only from our own measurements, and name the run of each value
 * here and in ../radio/notes/ble.md. No value may come from a library, the
 * ROM, ESP-IDF or a capture of them. A fault silences Bluetooth first
 * (silence.h), and ble_quiet.py checks that. */
#include "txdata.h"
#if S3_BLE_TX
const ble_tx_data_t ble_tx_data = {0};

/* The least margin the evidence needs, or 0 if it does not count. */
static unsigned least_margin(const phy_tx_evidence_t *e)
{
    switch (e->basis) {
    case PHY_TX_BY_DETECTOR:
        return PHY_TX_DETECTOR_MARGIN;
    case PHY_TX_BY_RECEIVER:
        return PHY_TX_RECEIVER_MARGIN;
    case PHY_TX_BY_SUBSTITUTION:
        return e->same_setup && e->references >= PHY_TX_REFERENCES && e->positions >= PHY_TX_POSITIONS &&
               e->frames >= PHY_TX_FRAMES ? PHY_TX_SUBSTITUTION_MARGIN : 0;
    case PHY_TX_UNPROVEN:
        break;
    }
    return 0;
}

static int bound(const ble_tx_data_t *d, int measured, unsigned tsens_raw)
{
    const phy_tx_evidence_t *e = &d->evidence;
    unsigned least = least_margin(e);
    if (!least || e->margin < least || measured < PHY_TX_FLOOR || !tsens_raw || !e->tsens_raw)
        return BLE_PERIPHERAL_NO_POWER;
    int moved = ((int)tsens_raw - e->tsens_raw) * 4386 / 1000; /* 0.1 degrees C */
    int beyond = (moved < 0 ? -moved : moved) - BLE_TX_DRIFT;
    int power = measured + e->margin + BLE_TX_SPREAD;
    if (beyond > 0)
        power += (beyond + BLE_TX_SLOPE_STEP - 1) / BLE_TX_SLOPE_STEP * BLE_TX_SLOPE;
    return power <= BLE_PERIPHERAL_CEILING ? power : BLE_PERIPHERAL_NO_POWER;
}

bool ble_tx_complete(const ble_tx_data_t *d)
{
    if (!d->timing_count || d->timing_count > BLE_TX_WORDS || d->points < 4 || d->points > BLE_TX_POINTS ||
        d->evidence.gain.pa != d->level.pa || d->evidence.gain.digital != d->level.digital ||
        d->evidence.setting != phy_tx_setting(&d->cal))
        return false;
    unsigned advertising = 0;
    for (unsigned i = 0; i < d->points; ++i) {
        unsigned mhz = d->point[i].mhz;
        if (bound(d, d->point[i].measured, d->evidence.tsens_raw) == BLE_PERIPHERAL_NO_POWER ||
            (i && mhz <= d->point[i - 1].mhz))
            return false;
        advertising += mhz == BLE_TX_LOW || mhz == BLE_TX_MIDDLE || mhz == BLE_TX_HIGH;
    }
    return advertising == 3;
}

int ble_tx_bound(const ble_tx_data_t *d, unsigned mhz, unsigned gain, unsigned tsens_raw)
{
    if (gain != d->gain)
        return BLE_PERIPHERAL_NO_POWER;
    for (unsigned i = 0; i < d->points && i < BLE_TX_POINTS; ++i) {
        const ble_tx_point_t *p = &d->point[i];
        if (p->mhz < mhz)
            continue;
        if (p->mhz > mhz && !i)
            break;
        int most = p->mhz > mhz && p[-1].measured > p->measured ? p[-1].measured : p->measured;
        return bound(d, most, tsens_raw);
    }
    return BLE_PERIPHERAL_NO_POWER;
}
#endif
