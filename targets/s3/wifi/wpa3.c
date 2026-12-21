/* HMAC (RFC 2104) on SHA-256, KDF and BIP (IEEE 802.11-2020 12.7.1.6.2
 * and 12.5.4), AES-CMAC (RFC 4493). */
#include "wpa3.h"
#include "frame.h"
#include <string.h>

void wifi_hmac256_begin(wifi_hmac256_t *h, const uint8_t *key, size_t size)
{
    uint8_t pad[64] = {0};
    if (size > sizeof pad) {
        s3_sha256_begin(&h->inner);
        s3_sha256_add(&h->inner, key, size);
        s3_sha256_end(&h->inner, pad);
    } else if (size) {
        memcpy(pad, key, size);
    }
    for (unsigned i = 0; i < sizeof pad; ++i)
        pad[i] ^= 0x36;
    s3_sha256_begin(&h->inner);
    s3_sha256_add(&h->inner, pad, sizeof pad);
    for (unsigned i = 0; i < sizeof pad; ++i)
        pad[i] ^= 0x36 ^ 0x5c;
    s3_sha256_begin(&h->outer);
    s3_sha256_add(&h->outer, pad, sizeof pad);
    wifi_wipe(pad, sizeof pad);
}

void wifi_hmac256_add(wifi_hmac256_t *h, const void *data, size_t size)
{
    s3_sha256_add(&h->inner, data, size);
}

void wifi_hmac256_end(wifi_hmac256_t *h, uint8_t mac[32])
{
    uint8_t digest[32];
    s3_sha256_end(&h->inner, digest);
    s3_sha256_add(&h->outer, digest, sizeof digest);
    s3_sha256_end(&h->outer, mac);
    wifi_wipe(digest, sizeof digest);
    wifi_wipe(h, sizeof *h);
}

void wifi_kdf(const uint8_t key[32], const char *label, const uint8_t *context, size_t context_size,
              uint8_t *out, size_t out_size)
{
    uint8_t digest[32], length[2] = {(uint8_t)(out_size * 8), (uint8_t)(out_size * 8 >> 8)};
    for (uint16_t i = 1; out_size; ++i) {
        uint8_t counter[2] = {(uint8_t)i, (uint8_t)(i >> 8)};
        wifi_hmac256_t h;
        wifi_hmac256_begin(&h, key, 32);
        wifi_hmac256_add(&h, counter, 2);
        wifi_hmac256_add(&h, label, strlen(label));
        wifi_hmac256_add(&h, context, context_size);
        wifi_hmac256_add(&h, length, 2);
        wifi_hmac256_end(&h, digest);
        size_t used = out_size < 32 ? out_size : 32;
        memcpy(out, digest, used);
        out += used;
        out_size -= used;
    }
    wifi_wipe(digest, sizeof digest);
}

void wifi_cmac_begin(wifi_cmac_t *c, const uint8_t key[16])
{
    memset(c, 0, sizeof *c);
    wifi_aes_key(&c->aes, key);
}

static void absorb(wifi_cmac_t *c)
{
    for (unsigned i = 0; i < 16; ++i)
        c->x[i] ^= c->last[i];
    wifi_aes_encrypt(&c->aes, c->x, c->x);
}

void wifi_cmac_add(wifi_cmac_t *c, const void *data, size_t size)
{
    const uint8_t *p = data;
    while (size--) {
        /* The last block waits: it is treated differently. */
        if (c->used == 16) {
            absorb(c);
            c->used = 0;
        }
        c->last[c->used++] = *p++;
    }
}

/* Double in GF(2^128). */
static void twice(uint8_t k[16])
{
    uint8_t carry = k[0] >> 7;
    for (unsigned i = 0; i < 15; ++i)
        k[i] = (uint8_t)(k[i] << 1 | k[i + 1] >> 7);
    k[15] = (uint8_t)(k[15] << 1) ^ (uint8_t)(0x87 & -carry);
}

void wifi_cmac_end(wifi_cmac_t *c, uint8_t mac[16])
{
    uint8_t k[16] = {0};
    wifi_aes_encrypt(&c->aes, k, k);
    twice(k);
    if (c->used < 16) {
        twice(k);
        c->last[c->used] = 0x80;
        memset(c->last + c->used + 1, 0, 15u - c->used);
    }
    for (unsigned i = 0; i < 16; ++i)
        c->last[i] ^= k[i];
    absorb(c);
    memcpy(mac, c->x, 16);
    wifi_wipe(k, sizeof k);
    wifi_wipe(c, sizeof *c);
}

/* Element ID, length, key ID (2), IPN (6), MIC (8). */
enum { MME = 18, MME_ID = 76, IPN = 4, TAG = 10 };

bool wifi_bip_open(const uint8_t igtk[16], unsigned id, uint64_t *ipn, const uint8_t *frame,
                   unsigned size)
{
    wifi_header_t h;
    if (!wifi_parse_header(frame, size, &h) || (h.kind & 0x0c) || (h.flags & WIFI_PROTECTED) ||
        h.size < MME)
        return false;
    const uint8_t *e = h.body + h.size - MME;
    if (e[0] != MME_ID || e[1] != MME - 2 || (e[2] | e[3] << 8) != (int)id)
        return false;
    uint64_t number = 0;
    for (unsigned i = 0; i < 6; ++i)
        number |= (uint64_t)e[IPN + i] << 8 * i;
    if (number <= *ipn)
        return false;
    /* AAD: masked frame control and the three addresses. */
    uint8_t control[2] = {frame[0], frame[1] & ~(WIFI_RETRY | WIFI_POWER | WIFI_MORE_DATA)};
    static const uint8_t zero[8];
    uint8_t mac[16];
    wifi_cmac_t c;
    wifi_cmac_begin(&c, igtk);
    wifi_cmac_add(&c, control, 2);
    wifi_cmac_add(&c, frame + 4, 18);
    wifi_cmac_add(&c, h.body, h.size - 8);
    wifi_cmac_add(&c, zero, 8);
    wifi_cmac_end(&c, mac);
    bool ok = wifi_equal(mac, e + TAG, 8);
    wifi_wipe(mac, sizeof mac);
    if (ok)
        *ipn = number;
    return ok;
}
