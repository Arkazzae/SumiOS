/* Take the Bluetooth core off the air from where nothing else may be trusted: a
 * fault, or the restart after one. The core answers inside an event without the
 * CPU, so a system that hangs would go on doing that until the event ends.
 *
 * One write to SYSCON, which has its clock whatever the state of the radio, so it
 * cannot hang. Bits 3 and 9 to 13 reset the baseband, the core and its low-power
 * half [header: ../radio/notes/ble.md, "Power-on"]. That a reset ends a packet in
 * flight is a [hypothesis]. ../radio/silence.h is the same for Wi-Fi. */
#pragma once
#include <stdint.h>

enum { S3_BLE_RESETS = 0x3E08 };

static inline __attribute__((always_inline)) void s3_ble_silence(volatile uint32_t *syscon)
{
    syscon[0x18 / 4] |= S3_BLE_RESETS;
}
