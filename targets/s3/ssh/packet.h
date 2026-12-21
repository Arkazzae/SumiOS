/* SSH binary packets, RFC 4253 section 6, with the AEAD ciphers OpenSSH
 * defines: chacha20-poly1305@openssh.com (PROTOCOL.chacha20poly1305) and
 * aes128-gcm@openssh.com and aes256-gcm@openssh.com (RFC 5647 framing,
 * OpenSSH's names). Before the first NEWKEYS packets are plain. The same
 * calls seal and open either direction, so a test server shares them. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SSH_PLAIN, SSH_CHACHA, SSH_AES128, SSH_AES256 };
enum { SSH_TAG = 16 };

typedef struct {
    uint8_t cipher;
    uint32_t seq;    /* RFC 4253 sequence number, the ChaCha20 nonce */
    uint8_t key[64]; /* ChaCha20: the payload key K_2, then the length key K_1 */
    uint8_t iv[12];  /* AES-GCM: 4 fixed bytes, then the invocation counter */
} ssh_keys_t;

/* Bytes still to read after the 4 length bytes: the rest of the packet
 * and the tag. 0 when the length is out of bounds or misaligned, or the
 * whole packet would exceed max bytes. */
size_t ssh_packet_rest(const ssh_keys_t *k, const uint8_t head[4], size_t max);
/* Checks and opens the packet of 4 + rest bytes at p in place. The
 * payload is left at p + 5. False on a bad tag or padding. Either way the
 * sequence number advances. */
bool ssh_packet_open(ssh_keys_t *k, uint8_t *p, size_t rest, size_t *payload);
/* Seals the payload of size bytes at p + 5 into a packet at p, at most cap
 * bytes. pad holds random bytes, of which up to 19 become padding.
 * Returns the bytes to send, 0 when it does not fit. The sequence number advances. */
size_t ssh_packet_seal(ssh_keys_t *k, uint8_t *p, size_t size, size_t cap, const uint8_t pad[32]);
