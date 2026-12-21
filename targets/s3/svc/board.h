/* The service layer in the Cardputer runtime (S3_SERVICES). */
#pragma once
#include <stdint.h>

/* Start the service network with a seed from the chip. No link is
 * attached: the Cardputer has no link with a default route until the
 * Wi-Fi station exists, so every service reports offline. Without a
 * seed the network stays off and the services are offline too. */
void svc_board_start(uint32_t now);
