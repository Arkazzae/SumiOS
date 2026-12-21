/* Trust for outbound TLS. Every host is checked against the built-in
 * Mozilla roots with path building, except a connection that brings its
 * own CA for mutual TLS, which trusts that CA alone. */
#include "svc.h"

#ifdef SVC_TEST_TRUST
static const uint8_t *test_ca;
static size_t test_ca_size;

void svc_trust_test_ca(const uint8_t *der, size_t size)
{
    test_ca = size ? der : NULL;
    test_ca_size = der ? size : 0;
}
#endif

bool svc_trust(tls_peer_t *peer, const svc_identity_t *identity)
{
    int64_t now = svc_utc();
    /* Certificate dates mean nothing until the clock is set. */
    if (now <= 0)
        return false;
    peer->now = now;
    if (identity) {
        if (!identity->ca || !identity->cert || !identity->key)
            return false;
        peer->roots = false;
        peer->ca = identity->ca;
        peer->ca_size = identity->ca_size;
        peer->cert = identity->cert;
        peer->cert_size = identity->cert_size;
        peer->key = identity->key;
        peer->key_size = identity->key_size;
        return true;
    }
    peer->roots = true;
#ifdef SVC_TEST_TRUST
    peer->ca = test_ca;
    peer->ca_size = test_ca_size;
#endif
    return true;
}
