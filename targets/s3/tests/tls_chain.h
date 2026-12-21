/* Disposable certificates for the TLS tests, made with OpenSSL at run time. */
#pragma once
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    EVP_PKEY *key;
    X509 *cert;
    uint8_t *der;
    size_t size;
} chain_cert_t;

typedef struct {
    const char *name;    /* subject common name */
    const char *san;     /* OpenSSL extension values, NULL to leave out */
    const char *usage;
    const char *purpose;
    const char *basic;
    const char *names;   /* nameConstraints */
    int64_t from, until;
    int bits;            /* RSA modulus size, 0 for an EC key */
    int curve;           /* 384 for P-384, else P-256 */
    int digest;          /* signature hash: 384 or 512, else SHA-256 */
    bool pss;            /* RSA-PSS signature by an RSA issuer */
    bool unknown;        /* add an unknown critical extension */
    EVP_PKEY *key;       /* reuse this key instead of making one */
} chain_spec_t;

/* A NULL issuer makes a self-signed certificate. */
bool chain_make(chain_cert_t *out, const chain_spec_t *spec, const chain_cert_t *issuer);
void chain_free(chain_cert_t *c);
bool chain_write(const chain_cert_t *c, const char *cert_path, const char *key_path);
/* The DER of a certificate, re-encoded after a change to it. */
bool chain_encode(chain_cert_t *c);
