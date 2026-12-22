/* Joins the MAC driver's power hook to the PHY. The driver calls the hook
 * with the context of its own configuration, which also serves its other
 * hooks. That context must begin with a wifi_radio_t.
 *
 * Only a build with both transmit switches on can include this file. */
#pragma once
#include "phy/txpower.h"
#include "../wifi/mac_tx.h"

_Static_assert((int)PHY_TX_NO_POWER == (int)WIFI_TX_NO_POWER,
               "the MAC must see an unknown power as unknown");
_Static_assert((int)PHY_TX_CEILING == (int)WIFI_TX_POWER_CEILING,
               "both sides cap the power at the same value");

typedef struct {
    const phy_tx_t *tx;     /* NULL refuses every frame */
} wifi_radio_t;

/* For wifi_tx_config_t.power. */
static inline int wifi_radio_power(void *context, unsigned channel, unsigned rate)
{
    const wifi_radio_t *radio = context;
    return radio ? phy_tx_power(radio->tx, channel, rate) : PHY_TX_NO_POWER;
}
