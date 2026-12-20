#pragma once
#include "crypto.h"

typedef struct {
    const char *name;
    const uint8_t (*issuers)[32];
    size_t count;
    int64_t now;
} tls_peer_t;

/* A direct, explicitly trusted issuing certificate. The peer sends
 * both certificates as DER. No general-purpose system trust store. */
bool tls_certificate(const tls_peer_t *peer, const uint8_t *leaf, size_t size,
                     const uint8_t *issuer, size_t issuer_size, tls_rsa_t *key);
