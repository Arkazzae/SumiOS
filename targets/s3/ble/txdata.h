/* What the product has to know before Bluetooth may send: the transmit half of
 * the core's timing words, one gain with the power that was measured at it,
 * and the PHY's two calls that hold and release the transmitter. The PHY has
 * no such calls yet, and nothing is measured: see txdata.c. */
#pragma once
#include "peripheral.h"
#if S3_BLE_TX
#include "../radio/phy/phy.h"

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
};

typedef struct {
    uint16_t mhz;
    int16_t eirp;               /* quarter dBm: measured, and the margin on top */
} ble_tx_point_t;

typedef struct {
    ble_core_field_t timing[BLE_TX_WORDS];
    uint8_t timing_count;
    uint8_t gain;               /* TXPWR of every packet */
    /* By frequency. It needs the three advertising channels and at least one
     * more, a data channel, all of one run at this gain. */
    ble_tx_point_t point[BLE_TX_POINTS];
    uint8_t points;
    /* The PHY's: release checks its own set-up and lets the transmitter go,
     * hold works from any state and also in the interrupt. */
    bool (*release)(phy_t *phy);
    void (*hold)(phy_t *phy);
} ble_tx_data_t;

extern const ble_tx_data_t ble_tx_data;

/* Whether all of it is there. */
bool ble_tx_complete(const ble_tx_data_t *data);
/* The most that leaves at this frequency, in quarter dBm: the higher of the
 * points on both sides, for nobody has shown a line between them.
 * BLE_PERIPHERAL_NO_POWER for another gain, outside the points and without
 * complete data. */
int ble_tx_power(const ble_tx_data_t *data, unsigned mhz, unsigned gain);
#endif
