/* The MAC driver's power hook on top of the PHY's statement of power. */
#include "test.h"
#include "../radio/wifi_power.h"
#include <stddef.h>

typedef struct {
    wifi_radio_t radio;     /* first, see wifi_power.h */
    unsigned other;
} firmware_t;

int main(void)
{
    static phy_t phy = {.channel = 6, .started = true, .tsens_raw = 117};
    static phy_tx_t tx = {
        .phy = &phy, .channel = 6, .released = true,
        .evidence = {.basis = PHY_TX_BY_RECEIVER, .channels = 1u << 6, .measured = -50, .margin = 60,
                     .tsens_raw = 115, .this_board = true},
    };
    phy.tx = &tx;
    firmware_t firmware = {.radio.tx = &tx, .other = 1};
    wifi_tx_config_t config = {.power = wifi_radio_power};
    CHECK_EQ(config.power(&firmware, 6, WIFI_RATE_1M), 10);
    CHECK_EQ(config.power(&firmware, 6, WIFI_RATE_6M), 10);
    CHECK_EQ(config.power(&firmware, 1, WIFI_RATE_1M), WIFI_TX_NO_POWER);
    tx.released = false;
    CHECK_EQ(config.power(&firmware, 6, WIFI_RATE_1M), WIFI_TX_NO_POWER);
    firmware.radio.tx = NULL;
    CHECK_EQ(config.power(&firmware, 6, WIFI_RATE_1M), WIFI_TX_NO_POWER);
    CHECK_EQ(config.power(NULL, 6, WIFI_RATE_1M), WIFI_TX_NO_POWER);
    TEST_END();
}
