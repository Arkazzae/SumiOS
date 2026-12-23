/* The measured data of the transmit path. **It is empty.** So phy_tx_open()
 * refuses it, phy_tx_release() fails and no frame can leave.
 *
 * Fill it in only from our own measurements, and name the run of each value
 * here and in ../notes/phy.md, "Inputs that are not in the repository". No
 * value may come from libphy, the ROM, ESP-IDF or a capture of them.
 *
 * - cal: programs of our own, with line values measured on the lines, and a
 *   capacitor pair that our own sweep supports.
 * - gain: what the board sent with. Its PA code is PHY_TX_PA (txpower.h).
 * - evidence: the measurement at that cal and gain, with phy_tx_setting() of
 *   cal as the lab image printed it, not as computed here, so that a value
 *   changed afterwards is refused. this_board stays false. The bound is
 *   measured + margin + PHY_TX_SPREAD and must not pass PHY_TX_CEILING.
 *
 * test_s3_phy_txdata checks either state: all empty, or complete. */
#include "txdata.h"
#if PHY_TRANSMIT
const phy_tx_data_t phy_tx_data = {
    .gain = {.pa = PHY_TX_PA},
    .evidence = {.basis = PHY_TX_UNPROVEN},
};
#endif
