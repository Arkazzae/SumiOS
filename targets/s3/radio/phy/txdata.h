/* What the product knows about its transmit path: the sequencer programs, the
 * output tuning, one gain and the measurement that vouches for its power.
 * Only a build with -DPHY_TRANSMIT=1 has it. See txdata.c. */
#pragma once
#include "txpower.h"
#if PHY_TRANSMIT
typedef struct {
    phy_tx_cal_t cal;
    phy_tx_gain_t gain;
    phy_tx_evidence_t evidence;
} phy_tx_data_t;

extern const phy_tx_data_t phy_tx_data;
#endif
