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

/* A private extension no client knows, marked critical. */
static bool unknown(X509 *cert)
{
    ASN1_OBJECT *oid = OBJ_txt2obj("1.3.6.1.4.1.99999.1", 1);
    ASN1_OCTET_STRING *value = ASN1_OCTET_STRING_new();
    bool ok = oid && value && ASN1_OCTET_STRING_set(value, (const unsigned char *)"\x05\x00", 2);
    X509_EXTENSION *ext = ok ? X509_EXTENSION_create_by_OBJ(NULL, oid, 1, value) : NULL;
    ok = ext && X509_add_ext(cert, ext, -1);
    X509_EXTENSION_free(ext);
    ASN1_OCTET_STRING_free(value);
    ASN1_OBJECT_free(oid);
    return ok;
}

static bool sign(X509 *cert, EVP_PKEY *key, const chain_spec_t *spec)
{
    const EVP_MD *md = spec->digest == 384 ? EVP_sha384() : spec->digest == 512 ? EVP_sha512() : EVP_sha256();
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_PKEY_CTX *pctx = NULL;
    bool ok = ctx && EVP_DigestSignInit(ctx, &pctx, md, NULL, key) > 0 &&
              (!spec->pss || (EVP_PKEY_CTX_set_rsa_padding(pctx, RSA_PKCS1_PSS_PADDING) > 0 &&
                              EVP_PKEY_CTX_set_rsa_pss_saltlen(pctx, RSA_PSS_SALTLEN_DIGEST) > 0)) &&
              X509_sign_ctx(cert, ctx) > 0;
    EVP_MD_CTX_free(ctx);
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
        out->key = spec->bits ? EVP_RSA_gen(spec->bits)
                              : EVP_PKEY_Q_keygen(NULL, NULL, "EC", spec->curve == 384 ? "P-384" : "P-256");
    X509 *c = out->cert = X509_new();
    if (!out->key || !c)
        return false;
    X509 *signer = issuer ? issuer->cert : c;
    /* Not the certificate's own name, which OpenSSL 4 gives out to read only. */
    X509_NAME *name = X509_NAME_new();
    bool ok = name && X509_set_version(c, 2) && ASN1_INTEGER_set(X509_get_serialNumber(c), serial++) &&
              X509_NAME_add_entry_by_txt(name, "O", MBSTRING_ASC, (const unsigned char *)"SumiOS tests",
                                         -1, -1, 0) &&
              X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, (const unsigned char *)spec->name,
                                         -1, -1, 0) &&
              X509_set_subject_name(c, name) &&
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
              extension(c, signer, NID_name_constraints, spec->names) && (!spec->unknown || unknown(c)) &&
              sign(c, issuer ? issuer->key : out->key, spec);
    X509_NAME_free(name);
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
