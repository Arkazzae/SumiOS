/* Holds and releases the transmitter for Bluetooth, as phy_tx_open() and
 * phy_tx_release() do for Wi-Fi, and says how much leaves. One radio, one
 * transmitter: the set-up is phy_tx_open()'s own, which gives all 32 gain entries,
 * 16 of them Bluetooth's, one gain. What differs is the evidence and that no
 * single channel is tuned: the core hops over all of them.
 *
 * It has run against a model only. What nobody has seen yet is listed in
 * ../radio/notes/ble.md, "Holding and releasing the transmitter". */
#pragma once
#include "txdata.h"
#if S3_BLE_TX
typedef struct {
    phy_tx_t path;
    volatile uint8_t tsens_raw; /* a copy: a reading in progress stands at 0 */
    volatile bool released;
} ble_tx_t;

/* After phy_start(), before the driver touches the core. Held on return, whatever
 * the result. False: no complete data, or the path is not as asked. */
bool ble_tx_open(ble_tx_t *tx, phy_t *phy, const ble_tx_data_t *data);
/* After phy_hop_fill(). Checks what can be read back and that all 40 channels have
 * a power, then lets the transmitter go. Anything else holds it. */
bool ble_tx_release(ble_tx_t *tx, phy_t *phy, const ble_tx_data_t *data);
/* Two register updates that wait for nothing, from any state and also in the
 * interrupt. Nothing after ble_tx_cut(). */
void ble_tx_hold(ble_tx_t *tx, phy_t *phy);
/* With the core stopped, before phy_stop(): hold, and see that the power lines are
 * zero. False: they were not and the domain has no power, so leave the PHY alone. */
bool ble_tx_close(ble_tx_t *tx, phy_t *phy);
/* A new reading of the temperature, not in the interrupt. False: the power is not
 * vouched for any more, and the transmitter is held. */
bool ble_tx_warm(ble_tx_t *tx, phy_t *phy, const ble_tx_data_t *data);
/* Quarter dBm, or BLE_PERIPHERAL_NO_POWER while held. Reads no register. */
int ble_tx_power(const ble_tx_t *tx, const ble_tx_data_t *data, unsigned mhz, unsigned gain);
/* The domain lost its power because a line would not go down. */
bool ble_tx_cut(const ble_tx_t *tx);
#endif
