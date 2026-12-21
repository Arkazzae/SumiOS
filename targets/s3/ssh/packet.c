/* SSH binary packets. The length field is plain for AES-GCM, where it is
 * the additional data, and encrypted with its own key for ChaCha20. Both
 * AEADs pad what follows the length to their block size, a plain packet
 * pads the whole packet to 8. */
#include "packet.h"
#include <string.h>
#include "../crypto/gcm.h"
#include "../tls/crypto.h"

static uint32_t load32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void store32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* The ChaCha20 nonce is the sequence number: 4 zero bytes for the high
 * half of the 64-bit counter word OpenSSH uses, then 8 bytes big-endian. */
static void nonce(const ssh_keys_t *k, uint8_t n[12])
{
    memset(n, 0, 8);
    store32(n + 8, k->seq);
}

static void gcm_next(ssh_keys_t *k)
{
    for (unsigned i = 12; i-- > 4;)
        if (++k->iv[i])
            break;
}

static unsigned block(const ssh_keys_t *k)
{
    return k->cipher == SSH_AES128 || k->cipher == SSH_AES256 ? 16 : 8;
}

static size_t gcm_key(const ssh_keys_t *k)
{
    return k->cipher == SSH_AES128 ? 16 : 32;
}

size_t ssh_packet_rest(const ssh_keys_t *k, const uint8_t head[4], size_t max)
{
    uint8_t plain[4];
    memcpy(plain, head, 4);
    if (k->cipher == SSH_CHACHA) {
        uint8_t n[12], stream[64];
        nonce(k, n);
        tls_chacha_block(k->key + 32, n, 0, stream);
        for (unsigned i = 0; i < 4; ++i)
            plain[i] ^= stream[i];
        vault_wipe(stream, sizeof stream);
    }
    uint32_t length = load32(plain);
    size_t tag = k->cipher ? SSH_TAG : 0;
    /* Padding length, a message type and 4 bytes of padding at least. */
    if (length < 6 || length > max || 4 + (size_t)length + tag > max)
        return 0;
    if (k->cipher ? length % block(k) : (4 + length) % 8)
        return 0;
    return length + tag;
}

bool ssh_packet_open(ssh_keys_t *k, uint8_t *p, size_t rest, size_t *payload)
{
    bool ok = true;
    size_t length = rest;
    if (k->cipher == SSH_CHACHA) {
        uint8_t n[12], key[64], tag[16];
        length -= SSH_TAG;
        nonce(k, n);
        tls_chacha_block(k->key, n, 0, key);
        tls_poly1305(key, p, 4 + length, tag);
        ok = tls_equal(tag, p + 4 + length, SSH_TAG);
        if (ok) {
            tls_chacha_block(k->key + 32, n, 0, key);
            for (unsigned i = 0; i < 4; ++i)
                p[i] ^= key[i];
            tls_chacha_xor(k->key, n, p + 4, length);
        }
        vault_wipe(key, sizeof key);
    } else if (k->cipher) {
        length -= SSH_TAG;
        ok = s3_gcm_open(k->key, gcm_key(k), k->iv, p, 4, p + 4, length, p + 4 + length);
        gcm_next(k);
    }
    ++k->seq;
    unsigned padding = p[4];
    if (!ok || padding < 4 || padding + 2 > length)
        return false;
    *payload = length - 1 - padding;
    return true;
}

size_t ssh_packet_seal(ssh_keys_t *k, uint8_t *p, size_t size, size_t cap, const uint8_t pad[32])
{
    unsigned b = block(k);
    size_t covered = k->cipher ? 1 + size : 5 + size;
    unsigned padding = b - (unsigned)(covered % b);
    if (padding < 4)
        padding += b;
    size_t length = 1 + size + padding, tag = k->cipher ? SSH_TAG : 0;
    if (!size || 4 + length + tag > cap || length > UINT32_MAX)
        return 0;
    store32(p, (uint32_t)length);
    p[4] = (uint8_t)padding;
    memcpy(p + 5 + size, pad, padding);
    if (k->cipher == SSH_CHACHA) {
        uint8_t n[12], key[64];
        nonce(k, n);
        tls_chacha_block(k->key + 32, n, 0, key);
        for (unsigned i = 0; i < 4; ++i)
            p[i] ^= key[i];
        tls_chacha_xor(k->key, n, p + 4, length);
        tls_chacha_block(k->key, n, 0, key);
        tls_poly1305(key, p, 4 + length, p + 4 + length);
        vault_wipe(key, sizeof key);
    } else if (k->cipher) {
        s3_gcm_seal(k->key, gcm_key(k), k->iv, p, 4, p + 4, length, p + 4 + length);
        gcm_next(k);
    }
    ++k->seq;
    return 4 + length + tag;
}
