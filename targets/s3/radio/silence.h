/* Take the Wi-Fi MAC off the air from where nothing else may be trusted: a
 * fault, or the restart after one. The hardware acknowledges frames without
 * the CPU, so a system that hangs would go on doing that until the reset.
 *
 * Two plain writes to SYSCON, which has its clock whatever the state of the
 * radio, so they cannot hang. The MAC's own registers are not touched: with the
 * modem without power or clock nobody has seen what an access does. */
#pragma once
#include <stdint.h>

#define S3_SYSCON ((volatile uint32_t *)0x60026000u)

static inline __attribute__((always_inline)) void s3_wifi_silence(volatile uint32_t *syscon)
{
    syscon[0x18 / 4] |= 1u << 2;    /* the MAC into reset */
    syscon[0x0c / 4] &= ~(1u << 1); /* the baseband off */
}
