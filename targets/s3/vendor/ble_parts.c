/* What Espressif's Bluetooth library calls besides its table. */
#include <stdint.h>

/* Its messages, and those of the PHY library, thrown away unread. The boot
 * ROM's ets_printf would write them to the USB port and wait for a reader, so
 * --wrap in build_ble.sh leads the calls here. */
#define QUIET(name) int name(const char *format, ...); \
    int name(const char *format, ...) { (void)format; return 0; }
QUIET(__wrap_ets_printf)
QUIET(phy_printf)
