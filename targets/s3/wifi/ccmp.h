/* CCMP (IEEE 802.11-2020 12.5.3): AES-128-CCM over data frames and unicast
 * robust management frames, with a 48-bit packet number and per-TID replay
 * counters. Software only until the chip's crypto engine is understood. */
#pragma once
#include "crypto.h"
#include "frame.h"

enum { WIFI_CCMP_OVERHEAD = 16, WIFI_REPLAY_SLOTS = 18 };

typedef struct {
    wifi_aes_t aes;
    uint64_t next;                       /* next packet number to send */
    uint64_t seen[WIFI_REPLAY_SLOTS];    /* last accepted, per TID; 16 is non-QoS, 17 management */
    uint8_t id;
    bool valid;
} wifi_key_t;

/* `rsc` is the six-octet little-endian receive sequence counter from
 * the EAPOL-Key frame, or NULL for zero. */
void wifi_key_set(wifi_key_t *k, const uint8_t tk[16], unsigned id, const uint8_t *rsc);
void wifi_key_clear(wifi_key_t *k);

/* Key ID of a protected frame's CCMP header, or -1. */
int wifi_ccmp_key_id(const uint8_t *frame, unsigned size);

/* Encrypts a plaintext frame in place. `room` must hold 16 more
 * octets. Returns the new size, or 0. */
unsigned wifi_ccmp_seal(wifi_key_t *k, uint8_t *frame, unsigned size, unsigned room);

/* Checks the replay counter and MIC, then removes the CCMP header and
 * MIC in place. Returns the plaintext frame size, or 0 if refused. */
unsigned wifi_ccmp_open(wifi_key_t *k, uint8_t *frame, unsigned size);
