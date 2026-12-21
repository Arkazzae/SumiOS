/* SHA-1 (FIPS 180-4), HMAC (RFC 2104), PBKDF2 (RFC 8018), the 802.11
 * PRF (IEEE 802.11-2020 12.7.1.2), AES-128 (FIPS 197), key wrap
 * (RFC 3394) and CCM (RFC 3610) as used by WPA2-PSK and CCMP. */
#include "crypto.h"
#include <string.h>

static uint32_t rotate(uint32_t x, unsigned n)
{
    return x << n | x >> (32 - n);
}

static uint32_t load32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void store32(uint8_t *p, uint32_t v)
{
    p[0] = v >> 24;
    p[1] = v >> 16;
    p[2] = v >> 8;
    p[3] = v;
}

void wifi_sha1_software(uint32_t state[5], const uint8_t block[64])
{
    uint32_t w[16], a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
    for (unsigned i = 0; i < 16; ++i)
        w[i] = load32(block + 4 * i);
    for (unsigned i = 0; i < 80; ++i) {
        if (i >= 16)
            w[i & 15] = rotate(w[(i + 13) & 15] ^ w[(i + 8) & 15] ^ w[(i + 2) & 15] ^ w[i & 15], 1);
        uint32_t f, k;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5a827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ed9eba1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8f1bbcdc;
        } else {
            f = b ^ c ^ d;
            k = 0xca62c1d6;
        }
        uint32_t t = rotate(a, 5) + f + e + k + w[i & 15];
        e = d;
        d = c;
        c = rotate(b, 30);
        b = a;
        a = t;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

wifi_compress_t *wifi_sha1_compress = wifi_sha1_software;

static const uint32_t initial[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};

void wifi_sha1_begin(wifi_sha1_t *s)
{
    memcpy(s->state, initial, sizeof initial);
    s->length = 0;
}

void wifi_sha1_add(wifi_sha1_t *s, const void *data, size_t size)
{
    const uint8_t *p = data;
    while (size) {
        unsigned at = s->length % 64, room = 64 - at;
        unsigned used = size < room ? (unsigned)size : room;
        memcpy(s->block + at, p, used);
        s->length += used;
        p += used;
        size -= used;
        if (at + used == 64)
            wifi_sha1_compress(s->state, s->block);
    }
}

void wifi_sha1_end(wifi_sha1_t *s, uint8_t digest[20])
{
    uint64_t bits = s->length * 8;
    unsigned at = s->length % 64;
    s->block[at++] = 0x80;
    if (at > 56) {
        memset(s->block + at, 0, 64 - at);
        wifi_sha1_compress(s->state, s->block);
        at = 0;
    }
    memset(s->block + at, 0, 56 - at);
    store32(s->block + 56, (uint32_t)(bits >> 32));
    store32(s->block + 60, (uint32_t)bits);
    wifi_sha1_compress(s->state, s->block);
    for (unsigned i = 0; i < 5; ++i)
        store32(digest + 4 * i, s->state[i]);
    wifi_wipe(s, sizeof *s);
}

static void pads(const uint8_t *key, size_t size, uint32_t inner[5], uint32_t outer[5])
{
    uint8_t block[64] = {0};
    if (size > 64) {
        wifi_sha1_t s;
        wifi_sha1_begin(&s);
        wifi_sha1_add(&s, key, size);
        wifi_sha1_end(&s, block);
    } else if (size) {
        memcpy(block, key, size);
    }
    for (unsigned i = 0; i < 64; ++i)
        block[i] ^= 0x36;
    memcpy(inner, initial, sizeof initial);
    wifi_sha1_compress(inner, block);
    for (unsigned i = 0; i < 64; ++i)
        block[i] ^= 0x36 ^ 0x5c;
    memcpy(outer, initial, sizeof initial);
    wifi_sha1_compress(outer, block);
    wifi_wipe(block, sizeof block);
}

static void resume(wifi_hmac_t *h, const uint32_t inner[5], const uint32_t outer[5])
{
    memcpy(h->inner.state, inner, 20);
    h->inner.length = 64;
    memcpy(h->outer, outer, 20);
}

void wifi_hmac_begin(wifi_hmac_t *h, const uint8_t *key, size_t size)
{
    uint32_t inner[5], outer[5];
    pads(key, size, inner, outer);
    resume(h, inner, outer);
    wifi_wipe(inner, sizeof inner);
    wifi_wipe(outer, sizeof outer);
}

void wifi_hmac_add(wifi_hmac_t *h, const void *data, size_t size)
{
    wifi_sha1_add(&h->inner, data, size);
}

void wifi_hmac_end(wifi_hmac_t *h, uint8_t mac[20])
{
    uint8_t digest[20];
    wifi_sha1_end(&h->inner, digest);
    wifi_sha1_t s;
    memcpy(s.state, h->outer, 20);
    s.length = 64;
    wifi_sha1_add(&s, digest, 20);
    wifi_sha1_end(&s, mac);
    wifi_wipe(digest, sizeof digest);
    wifi_wipe(h, sizeof *h);
}

void wifi_hmac(const uint8_t *key, size_t key_size, const void *data, size_t size, uint8_t mac[20])
{
    wifi_hmac_t h;
    wifi_hmac_begin(&h, key, key_size);
    wifi_hmac_add(&h, data, size);
    wifi_hmac_end(&h, mac);
}

/* One hash of exactly 20 bytes after a 64-byte prefix: 672 bits. */
static void short_hash(const uint32_t prefix[5], uint32_t value[5])
{
    uint8_t block[64] = {[20] = 0x80, [62] = 0x02, [63] = 0xa0};
    for (unsigned i = 0; i < 5; ++i)
        store32(block + 4 * i, value[i]);
    memcpy(value, prefix, 20);
    wifi_sha1_compress(value, block);
    wifi_wipe(block, 20);
}

bool wifi_pbkdf2_begin(wifi_pbkdf2_t *p, const char *pass, size_t pass_size, const uint8_t *salt,
                       size_t salt_size, uint32_t rounds, size_t out_size)
{
    memset(p, 0, sizeof *p);
    if (!rounds || !out_size || out_size > sizeof p->out || salt_size > sizeof p->salt)
        return false;
    pads((const uint8_t *)pass, pass_size, p->inner, p->outer);
    if (salt_size)
        memcpy(p->salt, salt, salt_size);
    p->salt_size = salt_size;
    p->rounds = rounds;
    p->blocks = (out_size + 19) / 20;
    p->tail = out_size - 20 * (p->blocks - 1);
    return true;
}

bool wifi_pbkdf2_step(wifi_pbkdf2_t *p, uint32_t budget)
{
    while (budget--) {
        if (!p->left) {
            if (p->block == p->blocks)
                return true;
            /* U1 = PRF(P, S || INT(i)) */
            uint8_t index[4], u[20];
            store32(index, ++p->block);
            wifi_hmac_t h;
            resume(&h, p->inner, p->outer);
            wifi_hmac_add(&h, p->salt, p->salt_size);
            wifi_hmac_add(&h, index, 4);
            wifi_hmac_end(&h, u);
            for (unsigned i = 0; i < 5; ++i)
                p->sum[i] = p->u[i] = load32(u + 4 * i);
            wifi_wipe(u, sizeof u);
            p->left = p->rounds - 1;
        } else {
            short_hash(p->inner, p->u);
            short_hash(p->outer, p->u);
            for (unsigned i = 0; i < 5; ++i)
                p->sum[i] ^= p->u[i];
            --p->left;
        }
        if (!p->left) {
            uint8_t *at = p->out + 20 * (p->block - 1);
            uint8_t word[20];
            for (unsigned i = 0; i < 5; ++i)
                store32(word + 4 * i, p->sum[i]);
            memcpy(at, word, p->block == p->blocks ? p->tail : 20);
            wifi_wipe(word, sizeof word);
        }
    }
    return !p->left && p->block == p->blocks;
}

void wifi_pbkdf2(const char *pass, size_t pass_size, const uint8_t *salt, size_t salt_size,
                 uint32_t rounds, uint8_t *out, size_t out_size)
{
    wifi_pbkdf2_t p;
    if (wifi_pbkdf2_begin(&p, pass, pass_size, salt, salt_size, rounds, out_size)) {
        while (!wifi_pbkdf2_step(&p, UINT32_MAX))
            ;
        memcpy(out, p.out, out_size);
    }
    wifi_wipe(&p, sizeof p);
}

bool wifi_psk_begin(wifi_pbkdf2_t *p, const char *pass, const uint8_t *ssid, size_t ssid_size)
{
    size_t size = 0;
    while (size < 64 && pass[size])
        ++size;
    if (size < 8 || size > 63 || !ssid_size || ssid_size > 32)
        return false;
    for (size_t i = 0; i < size; ++i)
        if (pass[i] < 32 || pass[i] > 126)
            return false;
    return wifi_pbkdf2_begin(p, pass, size, ssid, ssid_size, 4096, 32);
}

void wifi_prf(const uint8_t *key, size_t key_size, const char *label, const uint8_t *data,
              size_t data_size, uint8_t *out, size_t out_size)
{
    uint8_t zero = 0, digest[20];
    for (uint8_t i = 0; out_size; ++i) {
        wifi_hmac_t h;
        wifi_hmac_begin(&h, key, key_size);
        wifi_hmac_add(&h, label, strlen(label));
        wifi_hmac_add(&h, &zero, 1);
        wifi_hmac_add(&h, data, data_size);
        wifi_hmac_add(&h, &i, 1);
        wifi_hmac_end(&h, digest);
        size_t used = out_size < 20 ? out_size : 20;
        memcpy(out, digest, used);
        out += used;
        out_size -= used;
    }
    wifi_wipe(digest, sizeof digest);
}

/* AES-128. The S-box and its inverse come from the multiplicative
 * inverse in GF(2^8) and the affine map, computed on first use. */
static uint8_t sbox[256], inverse[256];

static uint8_t twice(uint8_t x)
{
    return (uint8_t)(x << 1) ^ (x & 0x80 ? 0x1b : 0);
}

static uint8_t multiply(uint8_t a, uint8_t b)
{
    uint8_t r = 0;
    while (b) {
        if (b & 1)
            r ^= a;
        a = twice(a);
        b >>= 1;
    }
    return r;
}

static void tables(void)
{
    if (sbox[0])
        return;
    for (unsigned x = 0; x < 256; ++x) {
        uint8_t v = 0;
        /* x^254 is the inverse of x, and 0 maps to 0. */
        if (x) {
            uint8_t power = x;
            v = 1;
            for (unsigned e = 254; e; e >>= 1) {
                if (e & 1)
                    v = multiply(v, power);
                power = multiply(power, power);
            }
        }
        unsigned r = v;
        for (unsigned s = 1; s < 5; ++s)
            r ^= (unsigned)(v << s | v >> (8 - s)) & 0xff;
        sbox[x] = (uint8_t)(r ^ 0x63);
        inverse[sbox[x]] = x;
    }
}

void wifi_aes_key(wifi_aes_t *a, const uint8_t key[16])
{
    tables();
    uint8_t *w = a->rounds, rc = 1;
    memcpy(w, key, 16);
    for (unsigned i = 16; i < 176; i += 4) {
        uint8_t t[4];
        memcpy(t, w + i - 4, 4);
        if (i % 16 == 0) {
            uint8_t first = t[0];
            t[0] = sbox[t[1]] ^ rc;
            t[1] = sbox[t[2]];
            t[2] = sbox[t[3]];
            t[3] = sbox[first];
            rc = twice(rc);
        }
        for (unsigned j = 0; j < 4; ++j)
            w[i + j] = w[i - 16 + j] ^ t[j];
    }
}

static void add(uint8_t s[16], const uint8_t *k)
{
    for (unsigned i = 0; i < 16; ++i)
        s[i] ^= k[i];
}

void wifi_aes_encrypt(const wifi_aes_t *a, const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16], t[16];
    memcpy(s, in, 16);
    add(s, a->rounds);
    for (unsigned r = 1; r <= 10; ++r) {
        /* SubBytes and ShiftRows: byte (column c, row j) at 4c + j. */
        for (unsigned c = 0; c < 4; ++c)
            for (unsigned j = 0; j < 4; ++j)
                t[4 * c + j] = sbox[s[4 * ((c + j) % 4) + j]];
        if (r < 10) {
            for (unsigned c = 0; c < 4; ++c) {
                uint8_t *p = t + 4 * c, all = p[0] ^ p[1] ^ p[2] ^ p[3];
                uint8_t first = p[0];
                for (unsigned j = 0; j < 4; ++j) {
                    uint8_t next = j < 3 ? p[j + 1] : first;
                    s[4 * c + j] = p[j] ^ all ^ twice(p[j] ^ next);
                }
            }
        } else {
            memcpy(s, t, 16);
        }
        add(s, a->rounds + 16 * r);
    }
    memcpy(out, s, 16);
    wifi_wipe(s, sizeof s);
    wifi_wipe(t, sizeof t);
}

void wifi_aes_decrypt(const wifi_aes_t *a, const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16], t[16];
    memcpy(s, in, 16);
    for (unsigned r = 10; r >= 1; --r) {
        add(s, a->rounds + 16 * r);
        if (r < 10) {
            for (unsigned c = 0; c < 4; ++c) {
                uint8_t p[4];
                memcpy(p, s + 4 * c, 4);
                for (unsigned j = 0; j < 4; ++j)
                    s[4 * c + j] = multiply(p[j], 14) ^ multiply(p[(j + 1) % 4], 11) ^
                                   multiply(p[(j + 2) % 4], 13) ^ multiply(p[(j + 3) % 4], 9);
            }
        }
        for (unsigned c = 0; c < 4; ++c)
            for (unsigned j = 0; j < 4; ++j)
                t[4 * ((c + j) % 4) + j] = inverse[s[4 * c + j]];
        memcpy(s, t, 16);
    }
    add(s, a->rounds);
    memcpy(out, s, 16);
    wifi_wipe(s, sizeof s);
    wifi_wipe(t, sizeof t);
}

static const uint8_t wrap_iv[8] = {0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6};

bool wifi_wrap(const uint8_t kek[16], const uint8_t *in, size_t size, uint8_t *out)
{
    if (size < 16 || size % 8)
        return false;
    wifi_aes_t a;
    wifi_aes_key(&a, kek);
    size_t n = size / 8;
    uint8_t b[16];
    memmove(out + 8, in, size);
    memcpy(b, wrap_iv, 8);
    for (unsigned j = 0; j < 6; ++j)
        for (size_t i = 1; i <= n; ++i) {
            memcpy(b + 8, out + 8 * i, 8);
            wifi_aes_encrypt(&a, b, b);
            uint64_t t = n * j + i;
            for (unsigned k = 0; k < 8; ++k)
                b[7 - k] ^= (uint8_t)(t >> 8 * k);
            memcpy(out + 8 * i, b + 8, 8);
        }
    memcpy(out, b, 8);
    wifi_wipe(&a, sizeof a);
    wifi_wipe(b, sizeof b);
    return true;
}

bool wifi_unwrap(const uint8_t kek[16], const uint8_t *in, size_t size, uint8_t *out)
{
    if (size < 24 || size % 8)
        return false;
    wifi_aes_t a;
    wifi_aes_key(&a, kek);
    size_t n = size / 8 - 1;
    uint8_t b[16], r[8];
    memcpy(b, in, 8);
    memmove(out, in + 8, size - 8);
    for (int j = 5; j >= 0; --j)
        for (size_t i = n; i >= 1; --i) {
            uint64_t t = n * (unsigned)j + i;
            for (unsigned k = 0; k < 8; ++k)
                b[7 - k] ^= (uint8_t)(t >> 8 * k);
            memcpy(b + 8, out + 8 * (i - 1), 8);
            wifi_aes_decrypt(&a, b, b);
            memcpy(out + 8 * (i - 1), b + 8, 8);
        }
    memcpy(r, b, 8);
    bool ok = wifi_equal(r, wrap_iv, 8);
    if (!ok)
        wifi_wipe(out, size - 8);
    wifi_wipe(&a, sizeof a);
    wifi_wipe(b, sizeof b);
    return ok;
}

/* CCM: CBC-MAC over B0, the length-prefixed AAD and the message,
 * then CTR from counter 1. Counter 0 masks the tag. */
static void mac(const wifi_aes_t *a, const uint8_t nonce[13], const uint8_t *aad, size_t aad_size,
                const uint8_t *data, size_t size, uint8_t x[16])
{
    uint8_t b[16];
    x[0] = (aad_size ? 0x40 : 0) | ((8 - 2) / 2) << 3 | (2 - 1);
    memcpy(x + 1, nonce, 13);
    x[14] = size >> 8;
    x[15] = size;
    wifi_aes_encrypt(a, x, x);
    if (aad_size) {
        memset(b, 0, 16);
        b[0] = aad_size >> 8;
        b[1] = aad_size;
        size_t used = aad_size < 14 ? aad_size : 14;
        memcpy(b + 2, aad, used);
        aad += used;
        aad_size -= used;
        add(x, b);
        wifi_aes_encrypt(a, x, x);
        while (aad_size) {
            used = aad_size < 16 ? aad_size : 16;
            memset(b, 0, 16);
            memcpy(b, aad, used);
            aad += used;
            aad_size -= used;
            add(x, b);
            wifi_aes_encrypt(a, x, x);
        }
    }
    while (size) {
        size_t used = size < 16 ? size : 16;
        for (size_t i = 0; i < used; ++i)
            x[i] ^= data[i];
        data += used;
        size -= used;
        wifi_aes_encrypt(a, x, x);
    }
}

static void counter(const wifi_aes_t *a, const uint8_t nonce[13], uint8_t *data, size_t size,
                    uint8_t tag[8])
{
    uint8_t block[16], stream[16];
    block[0] = 2 - 1;
    memcpy(block + 1, nonce, 13);
    block[14] = block[15] = 0;
    wifi_aes_encrypt(a, block, stream);
    for (unsigned i = 0; i < 8; ++i)
        tag[i] ^= stream[i];
    for (unsigned n = 1; size; ++n) {
        block[14] = n >> 8;
        block[15] = n;
        wifi_aes_encrypt(a, block, stream);
        size_t used = size < 16 ? size : 16;
        for (size_t i = 0; i < used; ++i)
            data[i] ^= stream[i];
        data += used;
        size -= used;
    }
    wifi_wipe(stream, sizeof stream);
}

void wifi_ccm_seal(const wifi_aes_t *a, const uint8_t nonce[13], const uint8_t *aad, size_t aad_size,
                   uint8_t *data, size_t size, uint8_t tag[8])
{
    uint8_t x[16];
    mac(a, nonce, aad, aad_size, data, size, x);
    memcpy(tag, x, 8);
    counter(a, nonce, data, size, tag);
    wifi_wipe(x, sizeof x);
}

bool wifi_ccm_open(const wifi_aes_t *a, const uint8_t nonce[13], const uint8_t *aad, size_t aad_size,
                   uint8_t *data, size_t size, const uint8_t tag[8])
{
    uint8_t x[16], expected[8] = {0};
    counter(a, nonce, data, size, expected);
    mac(a, nonce, aad, aad_size, data, size, x);
    for (unsigned i = 0; i < 8; ++i)
        expected[i] ^= x[i];
    bool ok = wifi_equal(expected, tag, 8);
    if (!ok)
        wifi_wipe(data, size);
    wifi_wipe(x, sizeof x);
    return ok;
}

bool wifi_equal(const void *a, const void *b, size_t size)
{
    const volatile uint8_t *x = a, *y = b;
    unsigned difference = 0;
    for (size_t i = 0; i < size; ++i)
        difference |= x[i] ^ y[i];
    return difference == 0;
}

void wifi_wipe(void *p, size_t size)
{
    volatile uint8_t *v = p;
    while (size--)
        *v++ = 0;
}
