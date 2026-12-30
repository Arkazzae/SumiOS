/* X.509 certificates (RFC 5280) for the TLS client: path building to a
 * trust anchor, the checks on each certificate, and signatures. */
#pragma once
#include "crypto.h"

enum { TLS_KEY_RSA = 1, TLS_KEY_P256, TLS_KEY_P384 };

/* A trust anchor of the built-in table, made by roots.py. */
typedef struct {
    const uint8_t *subject, *key; /* DER name; RSA modulus or 04 || x || y */
    uint16_t subject_size, key_size;
    uint8_t type, path; /* path: most intermediates below it, 255 for any */
} tls_root_t;
extern const tls_root_t tls_roots[];
extern const unsigned tls_root_count;

/* What one connection trusts and presents. Pointers stay valid until
 * tls_clear. At least one of roots, ca or pins must be given. */
typedef struct {
    const char *name;    /* lower-case DNS name, or an IPv4 or IPv6 literal */
    int64_t now;         /* seconds since 1970-01-01 UTC */
    bool roots;          /* trust the built-in Mozilla roots */
    bool alpn;           /* offer http/1.1 */
    const uint8_t *ca;   /* one more trusted CA certificate, DER */
    size_t ca_size;
    const uint8_t (*pins)[32]; /* SHA-256 of CA certificates trusted when the server sends them */
    size_t pin_count;
    const uint8_t *cert; /* client certificate and its private key, DER, for mutual TLS */
    size_t cert_size;
    const uint8_t *key;
    size_t key_size;
} tls_peer_t;

/* A public key: an RSA modulus without leading zeros, or 04 || x || y. */
typedef struct {
    const uint8_t *data;
    uint16_t size;
    uint8_t type;
    uint32_t e;
} tls_public_t;
typedef struct {
    uint16_t size;
    uint8_t type;
    uint32_t e;
    uint8_t data[TLS_RSA_BYTES];
} tls_key_t;

/* Signature schemes. TLS code points describe TLS signatures; the same
 * fields describe certificate signature algorithms. */
enum { TLS_PKCS1 = 1, TLS_PSS, TLS_ECDSA };
typedef struct {
    uint8_t kind, hash, curve; /* curve: required key type, 0 for any EC key */
    int16_t salt;
} tls_scheme_t;
/* RFC 8446 section 4.2.3 code points, false when unsupported. tls13
 * refuses PKCS#1 v1.5 and ties ECDSA hashes to curves. */
bool tls_scheme(unsigned code, bool tls13, tls_scheme_t *out);

/* One signature check in steps. */
typedef struct {
    uint8_t kind, size;
    int16_t salt;
    uint8_t hash[TLS_HASH_MAX];
    union {
        tls_rsa_job_t rsa;
        ec_job_t ec;
    } u;
} tls_verify_t;
bool tls_verify_start(tls_verify_t *v, const tls_public_t *key, const tls_scheme_t *scheme,
                      const uint8_t *hash, const uint8_t *sig, size_t sig_size);
bool tls_verify_step(tls_verify_t *v, const tls_public_t *key, unsigned budget);
bool tls_verify_result(tls_verify_t *v, const tls_public_t *key);

/* Path building over the certificates the server sent, in place. */
enum { TLS_CHAIN = 8, TLS_DEPTH = 6 };
typedef struct {
    uint16_t at[TLS_CHAIN], size[TLS_CHAIN]; /* certificates, from base */
    uint8_t count, depth;
    uint8_t path[TLS_DEPTH];                 /* server certificates from the leaf up */
    uint16_t next;                           /* next issuer candidate */
} tls_chain_t;
enum { TLS_CHAIN_FAIL = -1, TLS_CHAIN_DONE, TLS_CHAIN_CHECK };
/* Checks the leaf, then returns what tls_chain_next would. CHECK means that
 * v is ready to run. */
int tls_chain_begin(tls_chain_t *c, const tls_peer_t *peer, const uint8_t *base, tls_verify_t *v);
/* The key of the issuer being checked, for tls_verify_step. */
void tls_chain_key(const tls_chain_t *c, const tls_peer_t *peer, const uint8_t *base, tls_public_t *key);
/* After a check finished: accept or try the next candidate. A signature
 * that verified since the start is not computed again (cert.c). */
int tls_chain_next(tls_chain_t *c, const tls_peer_t *peer, const uint8_t *base, tls_verify_t *v, bool ok);
/* The leaf's public key, once the chain is done. */
bool tls_chain_leaf(const tls_chain_t *c, const uint8_t *base, tls_key_t *key);

/* Host names: lower-case DNS names or IP literals. ip receives 4 or 16
 * bytes for a literal and the result is its size, 0 for a DNS name,
 * negative when invalid. */
int tls_host(const char *name, uint8_t ip[16]);
void tls_key_view(const tls_key_t *key, tls_public_t *view);
/* A SubjectPublicKeyInfo: RSA 2048 to 4096 bits, P-256 or P-384. */
bool tls_read_key(const uint8_t *spki, size_t size, tls_public_t *key);

/* PEM, RFC 7468. Finds the first block with this label and decodes it in
 * place to the start of text. A NULL label takes any private key block.
 * Returns the DER size or one of these. */
enum { TLS_PEM_NONE = -1, TLS_PEM_BAD = -2, TLS_PEM_ENCRYPTED = -3 };
int tls_pem(uint8_t *text, size_t size, const char *label);

/* A private key for mutual TLS: RSA of 2048 to 4096 bits with both
 * primes half the modulus, or P-256. Points into the DER. */
typedef struct {
    uint8_t type;
    tls_rsa_private_t rsa;
    const uint8_t *d;       /* P-256 scalar, 32 bytes */
    const uint8_t *point;   /* P-256 public key when the DER holds it, else NULL */
} tls_private_t;
/* PKCS#1 RSAPrivateKey, SEC1 ECPrivateKey or an unencrypted PKCS#8
 * PrivateKeyInfo. Returns 0, TLS_PEM_ENCRYPTED for an
 * EncryptedPrivateKeyInfo or TLS_PEM_BAD. */
int tls_private_read(const uint8_t *der, size_t size, tls_private_t *key);
/* The public key of a certificate that parses, without other checks. */
bool tls_cert_key(const uint8_t *cert, size_t size, tls_public_t *key);
/* True when the certificate's public key belongs to this private key. */
bool tls_private_matches(const tls_private_t *key, const uint8_t *cert, size_t cert_size);
