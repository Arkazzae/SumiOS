/* What Espressif's Bluetooth library calls besides its table. */
#include <stdint.h>

/* Its messages, and those of the PHY library, thrown away unread. The boot
 * ROM's ets_printf would write them to the USB port and wait for a reader, so
 * --wrap leads the calls here. Beside Wi-Fi parts.c has the second one. */
#define QUIET(name) int name(const char *format, ...); \
    int name(const char *format, ...) { (void)format; return 0; }
QUIET(__wrap_ets_printf)
__attribute__((weak)) QUIET(phy_printf)
