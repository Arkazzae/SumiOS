#pragma once
#include "cert.h"

/* A single TLS 1.3 connection, no resumption, no early data.
 * The caller owns the buffers, TCP retransmission and deadlines. */
enum { TLS_WIRE = 16384 + 256, TLS_SEND = 512 };
typedef struct {
    uint8_t key[32], iv[12];
    uint64_t sequence;
} tls_traffic_t;
typedef struct {
    tls_peer_t peer;
    enum {
        TLS_PUBLIC, TLS_HELLO, TLS_SHARED, TLS_OPTIONS, TLS_CERT,
        TLS_PROOF, TLS_FINISHED, TLS_REPLY, TLS_ACTIVE, TLS_DONE, TLS_CLOSED, TLS_FAILED
    } phase;
    s3_sha256_t transcript;
    tls_traffic_t read, write;
    uint8_t secret[32], client[32], server[32], scalar[32];
    union { tls_ladder_t ladder; tls_rsa_t signing; };
    unsigned headers, have, fragment;
    uint8_t header[5], wire[TLS_WIRE];
} tls_client_t;

typedef bool tls_data_fn(void *context, const uint8_t *data, size_t size);

/* The peer's name and issuers must stay valid until tls_clear. The name
 * is a lower-case DNS name. randomness holds the client random and the
 * X25519 secret and must come from a strong source. */
bool tls_begin(tls_client_t *t, const tls_peer_t *peer, const uint8_t randomness[64]);
/* Return output bytes to send or a negative result on failure. */
int tls_poll(tls_client_t *t, uint8_t out[TLS_SEND]);
/* Consume up to one record. Returns bytes used, negative on failure,
 * zero while the key exchange needs another tls_poll. */
int tls_read(tls_client_t *t, const uint8_t *src, size_t n, tls_data_fn *data, void *context);
/* Seal at most TLS_SEND - 22 bytes of application data into one record. */
int tls_write(tls_client_t *t, const uint8_t *data, size_t size, uint8_t out[TLS_SEND]);
/* After the server's close_notify the phase is TLS_DONE. tls_close returns
 * this side's close_notify record, if a connection was up, and clears. */
int tls_close(tls_client_t *t, uint8_t out[TLS_SEND]);
void tls_clear(tls_client_t *t);
