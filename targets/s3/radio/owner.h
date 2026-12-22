/* Who has the PHY. It serves Wi-Fi or Bluetooth, not both: each sets the
 * channel, the gain memory and the baseband its own way. The first one that
 * asks gets it and keeps it until it gives it back. Nobody is pushed out:
 * the second one is refused, and tells its user who has it.
 *
 * Take it before the first radio register is touched, give it back after
 * phy_stop() has returned. While somebody owns it, the CPU clock must not
 * change either: the delays of the PHY code are counted in cycles.
 *
 * For the scheduler and its fibers, not for interrupts. */
#pragma once
#include <stdbool.h>

typedef enum { S3_PHY_FREE, S3_PHY_WIFI, S3_PHY_BLUETOOTH } s3_phy_owner_t;

/* True when it is yours, also if it was before. */
bool s3_phy_take(s3_phy_owner_t who);
/* Nothing if it is not yours. */
void s3_phy_give(s3_phy_owner_t who);
s3_phy_owner_t s3_phy_owner(void);
