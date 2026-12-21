#pragma once
#include "client.h"

/* One TLS 1.3 server connection (RFC 8446) for the Portal: an ECDSA P-256
 * certificate, X25519 or P-256 key exchange, TLS_AES_128_GCM_SHA256 or
 * TLS_CHACHA20_POLY1305_SHA256, ALPN http/1.1. No TLS 1.2, resumption,
 * early data or client certificates. The caller owns TCP and deadlines,
 * as with the client; the phases are those of tls_client_t. */

/* The device's certificate and private key, shared by every connection.
 * Both point into caller memory that must stay valid while a connection
 * uses them. */
typedef struct {
    const uint8_t *cert; /* DER X.509 certificate with a P-256 key */
    const uint8_t *key;  /* DER SEC1 ECPrivateKey or PKCS#8 PrivateKeyInfo */
    uint16_t cert_size, key_size;
} tls_identity_t;
enum {
    TLS_IDENTITY_OK = 0,
    TLS_IDENTITY_CERT = -1,      /* no certificate, or not one we can use */
    TLS_IDENTITY_KEY = -2,       /* no private key, or not P-256 */
    TLS_IDENTITY_ENCRYPTED = -3, /* the key is encrypted with a password */
    TLS_IDENTITY_MISMATCH = -4,  /* the key does not belong to the certificate */
};
enum { TLS_IDENTITY_MAX = 8192 }; /* largest certificate and key */
/* The PEM files the release Portal keeps on the card, portal.crt and
 * portal.key, decoded in place. A key without its public half costs one
 * P-256 multiplication here, outside the budget. */
int tls_identity_pem(tls_identity_t *id, uint8_t *cert, size_t cert_size, uint8_t *key, size_t key_size);
int tls_identity_der(tls_identity_t *id, const uint8_t *cert, size_t cert_size, const uint8_t *key,
                     size_t key_size);

typedef struct {
    const tls_identity_t *id;
    uint8_t phase;   /* TLS_HANDSHAKE ... TLS_FAILED */
    uint8_t state, job, cipher, group, pending, hellos, sid_size, bye_size;
    bool alpn, compat, ccs_sent, reading, writing;
    uint16_t suite;
    uint8_t sid[32], random[32], seed[32];
    uint8_t peer[65], mine[65]; /* key shares, X25519 or uncompressed P-256 */
    tls_digest_t transcript;    /* SHA-256 */
    tls_traffic_t read, write;
    uint8_t secret[32], client[32], server[32], expect[32];
    uint8_t bye[32]; /* the alert to send after a failure */
    union {
        tls_ladder_t ladder;
        ec_job_t ec;
    } u;
    unsigned headers, have, at, total, out_at, out_end, clear_end;
    uint8_t header[5], wire[TLS_WIRE];
} tls_server_t;

/* id must stay valid until tls_server_clear. randomness holds the server
 * random and a seed for the key share and the signature nonce, and must
 * come from a strong source. */
bool tls_server_begin(tls_server_t *s, const tls_identity_t *id, const uint8_t randomness[64]);
/* Does one budget of work. Returns bytes to send, zero, or -1 on failure.
 * After a failure it returns the alert record once, then -1. Call it until
 * it returns zero before tls_server_read and tls_server_write. */
int tls_server_poll(tls_server_t *s, uint8_t out[TLS_SEND]);
bool tls_server_busy(const tls_server_t *s);
/* Consumes up to one record. Returns bytes used, -1 on failure, zero while
 * tls_server_poll has work. Application data goes to data. */
int tls_server_read(tls_server_t *s, const uint8_t *src, size_t n, tls_data_fn *data, void *context);
/* Seals at most TLS_DATA bytes of application data into one record. Zero
 * while tls_server_poll has a record to send first. */
int tls_server_write(tls_server_t *s, const uint8_t *data, size_t size, uint8_t out[TLS_SEND]);
/* Returns this side's close_notify record, if a connection was up, and clears. */
int tls_server_close(tls_server_t *s, uint8_t out[TLS_SEND]);
void tls_server_clear(tls_server_t *s);
