/* What the product has to know before Bluetooth may send: the transmit half of
 * the core's timing words, the set-up of the transmit path, one gain and the
 * power that was measured with them. Nothing is measured: see txdata.c.
 *
 * The rules are those of Wi-Fi, ../radio/phy/txpower.h, on evidence of
 * Bluetooth's own: another modulation, other channels, another baseband. */
#pragma once
#include "peripheral.h"
#if S3_BLE_TX
#include "../radio/phy/txpower.h"

enum {
    BLE_TX_POINTS = 8,
    BLE_TX_WORDS = 4,
    BLE_TX_LOW = 2402, BLE_TX_MIDDLE = 2426, BLE_TX_HIGH = 2480, /* advertising */
    /* Our crystal was 11.7 +- 1.6 ppm off [measured], on one board in one
     * room. The rest is margin. */
    BLE_TX_PPM = 50,
    /* The longest that the interrupt may be late, us. It runs from flash and
     * finds none of itself in the cache, and s3_ble_hold is short of it. */
    BLE_TX_LATENCY = 1000,
    /* On top of what was measured, in quarter dB. Both are assumptions, the same
     * as Wi-Fi's: 6 dB for another board of this model, and 1 dB for every 10
     * degrees C begun beyond 15 from the evidence. */
    BLE_TX_SPREAD = 24,
    BLE_TX_DRIFT = 150,         /* 0.1 degrees C */
    BLE_TX_SLOPE = 4,
    BLE_TX_SLOPE_STEP = 100,    /* 0.1 degrees C */
};

typedef struct {
    uint16_t mhz;
    int16_t measured;           /* quarter dBm EIRP, the highest seen */
} ble_tx_point_t;

typedef struct {
    ble_core_field_t timing[BLE_TX_WORDS];
    uint8_t timing_count;
    uint8_t gain;               /* TXPWR of every packet: which of 16 equal entries */
    phy_tx_cal_t cal;           /* sequencer programs and output tuning */
    phy_tx_gain_t level;        /* what all entries hold */
    /* How it was measured. `channels` and `measured` stay 0: point[] has them. */
    phy_tx_evidence_t evidence;
    /* By frequency. It needs the three advertising channels and at least one
     * more, a data channel, all of one run with this set-up. */
    ble_tx_point_t point[BLE_TX_POINTS];
    uint8_t points;
} ble_tx_data_t;

extern const ble_tx_data_t ble_tx_data;

/* Whether all of it is there, belongs together and stays below the ceiling. */
bool ble_tx_complete(const ble_tx_data_t *data);
/* The most that leaves at this frequency, in quarter dBm, with the chip's sensor
 * at `tsens_raw`: the higher of the points on both sides, for nobody has shown a
 * line between them, with margin, spread and drift on top. BLE_PERIPHERAL_NO_POWER
 * for another gain, outside the points, above the ceiling or without a reading. */
int ble_tx_bound(const ble_tx_data_t *data, unsigned mhz, unsigned gain, unsigned tsens_raw);
#endif
