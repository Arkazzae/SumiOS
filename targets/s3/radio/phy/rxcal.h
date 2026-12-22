/* Receive calibration that needs no transmit path and no test tone: the
 * RC code of the channel filters, and the RX DC codes of the gain memory.
 * Private to the PHY. See ../notes/phy.md, "Receive calibration". */
#pragma once
#include "analog.h"
#include "phy.h"

/* Measure the filter RC code and write the RF-top trims from it. */
phy_status_t rxcal_filters(phy_t *phy, analog_t *a);

/* Gain code of ladder step `index`, 0 to PHY_GAINS - 1: bits 14:8 front-end
 * gain, bits 7:3 baseband stages, bits 2:0 fine step. */
uint16_t rxcal_ladder(unsigned index);

/* Find the RX DC codes for every gain of the ladder. The RF PLL must be
 * locked on a quiet frequency. Leaves the pbus in work mode. */
phy_status_t rxcal_dc(phy_t *phy, analog_t *a);

/* Write the gain memory from the ladder and the DC codes in `phy`. */
void rxcal_gain_memory(const phy_t *phy, const analog_t *a);

/* The two gain memory words of one ladder step, RX IQ correction zero. */
void rxcal_pack(const phy_t *phy, uint16_t gain, uint32_t *low, uint32_t *high);
