/* A scripted WireGuard peer for the tests, written separately from the
 * client in ../wg on OpenSSL 3 alone: X25519, ChaCha20-Poly1305,
 * BLAKE2s-256, keyed BLAKE2s (BLAKE2SMAC), HMAC and HKDF. It shares no
 * code or constants with the client, so a mistake on one side shows up
 * as a refusal on the other. Message layouts follow
 * https://www.wireguard.com/protocol/. It plays either role and can be
 * told to break the protocol in one place. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    /* Setup. */
    uint8_t secret[32], public_key[32], peer[32], psk[32];
    /* Breaks. */
    bool under_load;      /* answer an initiation without a valid mac2 with a cookie reply */
    bool wrong_psk;       /* use a different pre-shared key */
    /* Handshake state. */
    uint8_t ck[32], h[32], e[32], remote_e[32];
    uint32_t hs_local, hs_remote;
    uint8_t last_mac1[16]; /* of the last initiation received, for the cookie reply */
    uint8_t cookie[16];
    uint8_t greatest[12];
    /* Session. */
    uint8_t send[32], receive[32];
    uint64_t sent, received_max;
    uint32_t local, remote;
    bool session;
    /* What it saw. */
    unsigned initiations, responses, cookies, opened, refused;
    uint8_t last_stamp[12];
} peer_t;

/* A fresh key pair. */
void peer_keys(uint8_t secret[32], uint8_t public_key[32]);
void peer_public(const uint8_t secret[32], uint8_t public_key[32]);
void peer_base64(const uint8_t key[32], char out[45]);

/* Consume an initiation and write a response (92) or, under load
 * without mac2, a cookie reply (64). The size written, or -1 when the
 * initiation is refused. */
int peer_respond(peer_t *p, const uint8_t *in, size_t size, uint8_t *out);
/* Write an initiation (148) with the given TAI64N timestamp. */
size_t peer_initiate(peer_t *p, const uint8_t stamp[12], uint8_t *out);
/* Consume a response. */
bool peer_consume(peer_t *p, const uint8_t *in, size_t size);
/* A data message for plain (n bytes, padded to 16). */
size_t peer_seal(peer_t *p, const uint8_t *plain, size_t n, uint8_t *out);
/* Open a data message into out. The plaintext size, or -1. */
int peer_open(peer_t *p, const uint8_t *in, size_t size, uint8_t *out);
/* Recompute mac1 (and zero mac2) after a test changed a message. */
void peer_restamp(const uint8_t receiver_public[32], uint8_t *msg, size_t size);
/* A TAI64N stamp for unix seconds and nanoseconds. */
void peer_tai64n(uint64_t seconds, uint32_t nanos, uint8_t out[12]);
/* HChaCha20 from OpenSSL's ChaCha20 stream, for the vector check. */
void peer_hchacha(const uint8_t key[32], const uint8_t nonce[16], uint8_t out[32]);
/* Keyed BLAKE2s and HKDF over HMAC-BLAKE2s, for the vector checks. */
void peer_blake2s(const uint8_t *key, size_t key_size, size_t out_size, const void *data, size_t n, uint8_t *out);
void peer_hkdf(const uint8_t salt[32], const void *input, size_t n, uint8_t *out, size_t out_size);
void peer_hmac(const uint8_t *key, size_t key_size, const void *data, size_t n, uint8_t out[32]);
