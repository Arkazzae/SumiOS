/* RFC 4493 AES-CMAC and the functions of Bluetooth Core Specification
 * Vol 3 Part H 2.2. The specification writes every value most significant
 * octet first; packets carry them least significant first. Each function
 * reverses at its edges and works in the specification's order inside. */
#include "crypto.h"
#include "../wifi/crypto.h"
#include <string.h>

static void reverse(uint8_t *out, const uint8_t *in, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        out[i] = in[size - 1 - i];
}

/* Double in GF(2^128): shift left one bit, reduce with 0x87. */
static void twice(uint8_t out[16], const uint8_t in[16])
{
    uint8_t carry = in[0] >> 7;
    for (unsigned i = 0; i < 15; ++i)
        out[i] = (uint8_t)(in[i] << 1 | in[i + 1] >> 7);
    out[15] = (uint8_t)(in[15] << 1) ^ (uint8_t)(0x87 & -carry);
}

void ble_cmac(const uint8_t key[16], const uint8_t *message, size_t size, uint8_t mac[16])
{
    wifi_aes_t aes;
    uint8_t k1[16], k2[16], x[16] = {0}, last[16];
    wifi_aes_key(&aes, key);
    wifi_aes_encrypt(&aes, x, k1);
    twice(k1, k1);
    twice(k2, k1);
    size_t blocks = size ? (size + 15) / 16 : 1;
    bool whole = size && size % 16 == 0;
    for (size_t b = 0; b + 1 < blocks; ++b) {
        for (unsigned i = 0; i < 16; ++i)
            x[i] ^= message[16 * b + i];
        wifi_aes_encrypt(&aes, x, x);
    }
    size_t tail = size - 16 * (blocks - 1);
    memset(last, 0, sizeof last);
    memcpy(last, message + 16 * (blocks - 1), tail);
    if (!whole)
        last[tail] = 0x80;
    for (unsigned i = 0; i < 16; ++i)
        x[i] ^= last[i] ^ (whole ? k1[i] : k2[i]);
    wifi_aes_encrypt(&aes, x, mac);
    ble_wipe(&aes, sizeof aes);
    ble_wipe(k1, sizeof k1);
    ble_wipe(k2, sizeof k2);
    ble_wipe(x, sizeof x);
}

void ble_e(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
{
    wifi_aes_t aes;
    uint8_t k[16], block[16];
    reverse(k, key, 16);
    reverse(block, in, 16);
    wifi_aes_key(&aes, k);
    wifi_aes_encrypt(&aes, block, block);
    reverse(out, block, 16);
    ble_wipe(&aes, sizeof aes);
    ble_wipe(k, sizeof k);
    ble_wipe(block, sizeof block);
}

void ble_ah(const uint8_t irk[16], const uint8_t prand[3], uint8_t hash[3])
{
    uint8_t r[16] = {prand[0], prand[1], prand[2]}, out[16];
    ble_e(irk, r, out);
    memcpy(hash, out, 3);
}

bool ble_resolve(const uint8_t irk[16], const uint8_t address[6])
{
    if ((address[5] & 0xC0) != 0x40)
        return false;
    uint8_t hash[3];
    ble_ah(irk, address + 3, hash);
    return ble_equal(hash, address, 3);
}

void ble_c1(const uint8_t k[16], const uint8_t r[16], const uint8_t preq[7], const uint8_t pres[7],
            uint8_t iat, const uint8_t ia[6], uint8_t rat, const uint8_t ra[6], uint8_t out[16])
{
    /* p1 = pres || preq || rat' || iat' and p2 = padding || ia || ra. */
    uint8_t p1[16], p2[16] = {0}, x[16];
    p1[0] = iat;
    p1[1] = rat;
    memcpy(p1 + 2, preq, 7);
    memcpy(p1 + 9, pres, 7);
    memcpy(p2, ra, 6);
    memcpy(p2 + 6, ia, 6);
    for (unsigned i = 0; i < 16; ++i)
        x[i] = r[i] ^ p1[i];
    ble_e(k, x, x);
    for (unsigned i = 0; i < 16; ++i)
        x[i] ^= p2[i];
    ble_e(k, x, out);
    ble_wipe(x, sizeof x);
}

void ble_s1(const uint8_t k[16], const uint8_t r1[16], const uint8_t r2[16], uint8_t out[16])
{
    /* r' = r1' || r2', the low halves. */
    uint8_t r[16];
    memcpy(r, r2, 8);
    memcpy(r + 8, r1, 8);
    ble_e(k, r, out);
    ble_wipe(r, sizeof r);
}

/* CMAC with a key and a message assembled from little-endian pieces. */
static void mac_le(const uint8_t key_le[16], const uint8_t *message, size_t size, uint8_t out[16])
{
    uint8_t key[16], mac[16];
    reverse(key, key_le, 16);
    ble_cmac(key, message, size, mac);
    reverse(out, mac, 16);
    ble_wipe(key, sizeof key);
    ble_wipe(mac, sizeof mac);
}

void ble_f4(const uint8_t u[32], const uint8_t v[32], const uint8_t x[16], uint8_t z,
            uint8_t out[16])
{
    uint8_t m[65];
    reverse(m, u, 32);
    reverse(m + 32, v, 32);
    m[64] = z;
    mac_le(x, m, sizeof m, out);
}

void ble_f5(const uint8_t w[32], const uint8_t n1[16], const uint8_t n2[16], const uint8_t a1[7],
            const uint8_t a2[7], uint8_t mackey[16], uint8_t ltk[16])
{
    static const uint8_t salt[16] = {0x6C, 0x88, 0x83, 0x91, 0xAA, 0xF5, 0xA5, 0x38,
                                     0x60, 0x37, 0x0B, 0xDB, 0x5A, 0x60, 0x83, 0xBE};
    uint8_t secret[32], t[16], m[53];
    reverse(secret, w, 32);
    ble_cmac(salt, secret, 32, t);
    /* Counter || keyID "btle" || N1 || N2 || A1 || A2 || Length 256. */
    m[0] = 0;
    memcpy(m + 1, "btle", 4);
    reverse(m + 5, n1, 16);
    reverse(m + 21, n2, 16);
    reverse(m + 37, a1, 7);
    reverse(m + 44, a2, 7);
    m[51] = 1;
    m[52] = 0;
    uint8_t mac[16];
    ble_cmac(t, m, sizeof m, mac);
    reverse(mackey, mac, 16);
    m[0] = 1;
    ble_cmac(t, m, sizeof m, mac);
    reverse(ltk, mac, 16);
    ble_wipe(secret, sizeof secret);
    ble_wipe(t, sizeof t);
    ble_wipe(mac, sizeof mac);
}

void ble_f6(const uint8_t w[16], const uint8_t n1[16], const uint8_t n2[16], const uint8_t r[16],
            const uint8_t io[3], const uint8_t a1[7], const uint8_t a2[7], uint8_t out[16])
{
    uint8_t m[65];
    reverse(m, n1, 16);
    reverse(m + 16, n2, 16);
    reverse(m + 32, r, 16);
    reverse(m + 48, io, 3);
    reverse(m + 51, a1, 7);
    reverse(m + 58, a2, 7);
    mac_le(w, m, sizeof m, out);
}

uint32_t ble_g2(const uint8_t u[32], const uint8_t v[32], const uint8_t x[16], const uint8_t y[16])
{
    uint8_t m[80], out[16];
    reverse(m, u, 32);
    reverse(m + 32, v, 32);
    reverse(m + 64, y, 16);
    mac_le(x, m, sizeof m, out);
    return (uint32_t)out[0] | (uint32_t)out[1] << 8 | (uint32_t)out[2] << 16 |
           (uint32_t)out[3] << 24;
}

bool ble_equal(const void *a, const void *b, size_t size)
{
    return wifi_equal(a, b, size);
}

void ble_wipe(void *p, size_t size)
{
    wifi_wipe(p, size);
}
