/* Trust for outbound TLS. The current client pins issuing certificates,
 * so every host shares one pin list. A general client with a trust store
 * replaces only this file. */
#include "svc.h"

static const uint8_t (*pins)[32];
static size_t pin_count;

void svc_trust_pins(const uint8_t (*list)[32], size_t count)
{
    pins = count ? list : NULL;
    pin_count = list ? count : 0;
}

bool svc_trust(tls_peer_t *peer)
{
    int64_t now = svc_utc();
    /* Certificate dates mean nothing until the clock is set. */
    if (now <= 0 || !pin_count)
        return false;
    peer->issuers = pins;
    peer->count = pin_count;
    peer->now = now;
    return true;
}
