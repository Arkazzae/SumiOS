/* For an image that links the Portal without a RAM plan: ram.ld puts its
 * memory over the player's work and this behind it. */
#include "ram_plan.h"

enum { PLAYER = 43744 }; /* `work` in playback.c, see player-work in tools/ram. */
unsigned char ram_portal_rest[RAM_PORTAL_NET_SIZE - PLAYER];
