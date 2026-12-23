/* The measured data of Bluetooth's transmit side. **It is empty.** So
 * ble_tx_complete() says no, and s3_ble_radio_start() refuses before it has
 * touched a register.
 *
 * Fill it in only from our own measurements, and name the run of each value
 * here and in ../radio/notes/ble.md. No value may come from a library, the
 * ROM, ESP-IDF or a capture of them. */
#include "txdata.h"
#if S3_BLE_TX
const ble_tx_data_t ble_tx_data = {0};

bool ble_tx_complete(const ble_tx_data_t *d)
{
    if (!d->release || !d->hold || !d->timing_count || d->timing_count > BLE_TX_WORDS ||
        d->points < 4 || d->points > BLE_TX_POINTS)
        return false;
    unsigned advertising = 0;
    for (unsigned i = 0; i < d->points; ++i) {
        unsigned mhz = d->point[i].mhz;
        if (d->point[i].eirp <= BLE_PERIPHERAL_NO_POWER || d->point[i].eirp > BLE_PERIPHERAL_CEILING ||
            (i && mhz <= d->point[i - 1].mhz))
            return false;
        advertising += mhz == BLE_TX_LOW || mhz == BLE_TX_MIDDLE || mhz == BLE_TX_HIGH;
    }
    return advertising == 3;
}

int ble_tx_power(const ble_tx_data_t *d, unsigned mhz, unsigned gain)
{
    if (!ble_tx_complete(d) || gain != d->gain)
        return BLE_PERIPHERAL_NO_POWER;
    for (unsigned i = 0; i < d->points; ++i) {
        const ble_tx_point_t *p = &d->point[i];
        if (p->mhz == mhz)
            return p->eirp;
        if (p->mhz > mhz)
            return !i ? BLE_PERIPHERAL_NO_POWER : p->eirp > p[-1].eirp ? p->eirp : p[-1].eirp;
    }
    return BLE_PERIPHERAL_NO_POWER;
}
#endif
