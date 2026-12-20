#include "tls_chain.h"
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/x509v3.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static bool extension(X509 *cert, X509 *issuer, int nid, const char *value)
{
    if (!value)
        return true;
    X509V3_CTX ctx;
    X509V3_set_ctx(&ctx, issuer, cert, NULL, NULL, 0);
    X509_EXTENSION *ext = X509V3_EXT_nconf_nid(NULL, &ctx, nid, value);
    bool ok = ext && X509_add_ext(cert, ext, -1);
    X509_EXTENSION_free(ext);
    return ok;
}

bool chain_encode(chain_cert_t *c)
{
    OPENSSL_free(c->der);
    c->der = NULL;
    int n = i2d_X509(c->cert, &c->der);
    c->size = n > 0 ? (size_t)n : 0;
    return n > 0;
}

bool chain_make(chain_cert_t *out, const chain_spec_t *spec, const chain_cert_t *issuer)
{
    static long serial = 4096;
    memset(out, 0, sizeof *out);
    if (spec->key && EVP_PKEY_up_ref(spec->key))
        out->key = spec->key;
    else if (!spec->key)
        out->key = spec->bits ? EVP_RSA_gen(spec->bits) : EVP_PKEY_Q_keygen(NULL, NULL, "EC", "P-256");
    X509 *c = out->cert = X509_new();
    if (!out->key || !c)
        return false;
    X509 *signer = issuer ? issuer->cert : c;
    X509_NAME *name = X509_get_subject_name(c);
    bool ok = X509_set_version(c, 2) && ASN1_INTEGER_set(X509_get_serialNumber(c), serial++) &&
              X509_NAME_add_entry_by_txt(name, "O", MBSTRING_ASC, (const unsigned char *)"SumiOS tests",
                                         -1, -1, 0) &&
              X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, (const unsigned char *)spec->name,
                                         -1, -1, 0) &&
              X509_set_issuer_name(c, X509_get_subject_name(signer)) &&
              ASN1_TIME_set(X509_getm_notBefore(c), (time_t)spec->from) &&
              ASN1_TIME_set(X509_getm_notAfter(c), (time_t)spec->until) &&
              X509_set_pubkey(c, out->key) &&
              extension(c, signer, NID_basic_constraints, spec->basic) &&
              extension(c, signer, NID_key_usage, spec->usage) &&
              extension(c, signer, NID_ext_key_usage, spec->purpose) &&
              extension(c, signer, NID_subject_key_identifier, "hash") &&
              extension(c, signer, NID_authority_key_identifier, issuer ? "keyid:always" : NULL) &&
              extension(c, signer, NID_subject_alt_name, spec->san) &&
              X509_sign(c, issuer ? issuer->key : out->key, EVP_sha256()) > 0;
    return ok && chain_encode(out);
}

void chain_free(chain_cert_t *c)
{
    OPENSSL_free(c->der);
    X509_free(c->cert);
    EVP_PKEY_free(c->key);
    memset(c, 0, sizeof *c);
}

bool chain_write(const chain_cert_t *c, const char *cert_path, const char *key_path)
{
    FILE *f = fopen(cert_path, "w");
    bool ok = f && PEM_write_X509(f, c->cert);
    if (f && fclose(f))
        ok = false;
    if (!key_path)
        return ok;
    f = fopen(key_path, "w");
    ok = ok && f && PEM_write_PrivateKey(f, c->key, NULL, NULL, 0, NULL, NULL);
    if (f && fclose(f))
        ok = false;
    return ok;
}
