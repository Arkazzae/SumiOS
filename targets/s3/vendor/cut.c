/* The modem's supply, taken away by CPU0. radio.c's own vr_cut() takes this
 * file's place where Bluetooth is joined: then leave this one out. */
#include "cut.h"
#include <stdint.h>

#ifndef REG                         /* the tests have their own */
#define REG(address) (*(volatile uint32_t *)(address))
#endif

/* As vr_supply(false) in radio.c, without the kernel and the bus lock, which
 * vp_stop() has given back. The next vr_supply(true) forgets what was on. */
void vr_cut(void)
{
    REG(0x60008094u) |= 1u << 28;   /* RTC_CNTL_DIG_ISO */
    REG(0x60008090u) |= 1u << 17;   /* RTC_CNTL_DIG_PWC */
    REG(0x60026014u) &= ~0x31fcfu;  /* SYSCON_WIFI_CLK_EN */
}
