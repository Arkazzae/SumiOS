/* AES-CCM for data PDUs, Core Vol 6 Part E, on the shared AES-128. */
#include "ll.h"
#include "crypto.h"
#include "../wifi/crypto.h"
#include <string.h>

/* The block that starts the MAC (flags 0x49) or a counter block (0x01):
 * flags, the 39-bit counter with the direction on top, the IV, a number. */
static void block(uint8_t b[16], uint8_t flags, const uint8_t iv[8], uint64_t counter,
                  bool from_central, unsigned number)
{
    b[0] = flags;
    for (unsigned i = 0; i < 5; ++i)
        b[1 + i] = (uint8_t)(counter >> (8 * i));
    b[5] = (uint8_t)((b[5] & 0x7F) | (from_central ? 0x80 : 0));
    memcpy(b + 6, iv, 8);
    b[14] = (uint8_t)(number >> 8);
    b[15] = (uint8_t)number;
}

static void mac(const wifi_aes_t *aes, const uint8_t iv[8], uint64_t counter, bool from_central,
                uint8_t header, const uint8_t *data, unsigned size, uint8_t x[16])
{
    block(x, 0x49, iv, counter, from_central, size);
    wifi_aes_encrypt(aes, x, x);
    x[1] ^= 1;             /* One octet of additional data: */
    x[2] ^= header & 0xE3; /* the header without NESN, SN and MD. */
    wifi_aes_encrypt(aes, x, x);
    for (unsigned i = 0; i < size; i += 16) {
        for (unsigned j = 0; j < 16 && i + j < size; ++j)
            x[j] ^= data[i + j];
        wifi_aes_encrypt(aes, x, x);
    }
}

static void stream(const wifi_aes_t *aes, const uint8_t iv[8], uint64_t counter, bool from_central,
                   uint8_t *data, unsigned size, uint8_t mic[4])
{
    uint8_t s[16];
    block(s, 0x01, iv, counter, from_central, 0);
    wifi_aes_encrypt(aes, s, s);
    for (unsigned i = 0; i < 4; ++i)
        mic[i] ^= s[i];
    for (unsigned i = 0; i < size; i += 16) {
        block(s, 0x01, iv, counter, from_central, i / 16 + 1);
        wifi_aes_encrypt(aes, s, s);
        for (unsigned j = 0; j < 16 && i + j < size; ++j)
            data[i + j] ^= s[j];
    }
    ble_wipe(s, sizeof s);
}

void ble_ccm_seal(const uint8_t key[16], const uint8_t iv[8], uint64_t counter, bool from_central,
                  uint8_t header, uint8_t *data, unsigned size, uint8_t mic[4])
{
    wifi_aes_t aes;
    uint8_t x[16];
    wifi_aes_key(&aes, key);
    mac(&aes, iv, counter, from_central, header, data, size, x);
    memcpy(mic, x, 4);
    stream(&aes, iv, counter, from_central, data, size, mic);
    ble_wipe(&aes, sizeof aes);
}

bool ble_ccm_open(const uint8_t key[16], const uint8_t iv[8], uint64_t counter, bool from_central,
                  uint8_t header, uint8_t *data, unsigned size, const uint8_t mic[4])
{
    wifi_aes_t aes;
    uint8_t x[16], got[4];
    wifi_aes_key(&aes, key);
    memcpy(got, mic, 4);
    stream(&aes, iv, counter, from_central, data, size, got);
    mac(&aes, iv, counter, from_central, header, data, size, x);
    ble_wipe(&aes, sizeof aes);
    return ble_equal(got, x, 4);
}
