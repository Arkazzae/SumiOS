/* What both closed drivers tell the log about CPU1. `who` is 0 for Wi-Fi and
 * VL_BLE for Bluetooth. CPU0 only. */
#pragma once
#include <stdint.h>

/* Where CPU1 stopped, if it did. Before the next vp_start(). */
void vt_fault(uint32_t now, unsigned who);
/* How it got along with CPU0: the changes of the flash, and the analog bus. */
void vt_across(uint32_t now, unsigned who);
