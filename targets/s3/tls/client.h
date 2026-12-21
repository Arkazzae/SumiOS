#pragma once
#include "cert.h"

/* One TLS 1.3 or TLS 1.2 client connection, no resumption, no early data.
 * The caller owns the buffers, TCP retransmission and deadlines. */
enum {
    TLS_WIRE = 16384 + 256, /* one full record */
    TLS_SEND = 512,         /* the largest record tls_poll and tls_write make */
    TLS_DATA = TLS_SEND - 29,
    TLS_BUDGET = 40000,     /* 32-bit multiply-adds per tls_poll */
};
enum { TLS_HANDSHAKE, TLS_ACTIVE, TLS_DONE, TLS_CLOSED, TLS_FAILED };

typedef struct {
    uint8_t key[32], iv[12];
    uint64_t sequence;
} tls_traffic_t;

typedef struct {
    tls_peer_t peer;
    uint8_t phase;              /* one of the values above */
    uint8_t version;            /* 12 or 13 once the server chose */
    bool alpn;                  /* the server chose http/1.1 */
    uint8_t state, job, pending, cipher, hash, shared;
    bool retried, requested, ems, reading, writing;
    uint16_t suite, group, scheme, mark, mark_size;
    tls_digest_t transcript[2]; /* SHA-256 and SHA-384 */
    tls_traffic_t read, write;
    uint8_t secret[48], client[48], server[48]; /* 1.3 secrets, or the 1.2 master secret */
    uint8_t random[32], server_random[32], seed[32], share[97], proof[64];
    tls_chain_t chain;
    tls_key_t leaf;
    union {
        tls_ladder_t ladder;
        ec_job_t ec;
        tls_verify_t verify;
        tls_rsa_sign_t sign;
        tls_rsa_job_t check;
    } u;
    unsigned headers, have, at, total, out_at, out_end;
    uint8_t header[5], wire[TLS_WIRE];
} tls_client_t;

typedef bool tls_data_fn(void *context, const uint8_t *data, size_t size);

/* Pointers in peer must stay valid until tls_clear. randomness holds the
 * client random and a seed for every key share and signature, and must
 * come from a strong source. False when peer is incomplete, or its client
 * key does not parse or does not match its certificate. */
bool tls_begin(tls_client_t *t, const tls_peer_t *peer, const uint8_t randomness[64]);
/* Does one budget of work. Returns bytes to send, zero, or a negative
 * result on failure. Call it until it returns zero before tls_read. */
int tls_poll(tls_client_t *t, uint8_t out[TLS_SEND]);
/* True while tls_poll has work or output left. tls_read takes nothing
 * then, so a caller with input waiting polls first. */
bool tls_busy(const tls_client_t *t);
/* Consumes up to one record. Returns bytes used, negative on failure,
 * zero while tls_poll has work. */
int tls_read(tls_client_t *t, const uint8_t *src, size_t n, tls_data_fn *data, void *context);
/* Seals at most TLS_DATA bytes of application data into one record. */
int tls_write(tls_client_t *t, const uint8_t *data, size_t size, uint8_t out[TLS_SEND]);
/* After the server's close_notify the phase is TLS_DONE. tls_close returns
 * this side's close_notify record, if a connection was up, and clears. */
int tls_close(tls_client_t *t, uint8_t out[TLS_SEND]);
void tls_clear(tls_client_t *t);
