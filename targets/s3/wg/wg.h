/* WireGuard for one peer: the Noise_IKpsk2 handshake in both roles, the
 * cookie reply, the transport data messages and the timers of the
 * whitepaper (section 6). No allocation, no blocking and no network:
 * datagrams come in through wg_receive and leave through the send hook.
 * X25519 runs as a stepped ladder from wg_tick, a budget at a time, so a
 * handshake never holds the scheduler for a whole scalar multiplication.
 *
 * Times are milliseconds modulo 2^32, as the scheduler counts them. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../tls/crypto.h"

/* Whitepaper section 6.1, in milliseconds and messages. */
#define WG_REKEY_AFTER_MESSAGES (UINT64_C(1) << 60)
#define WG_REJECT_AFTER_MESSAGES (UINT64_MAX - (UINT64_C(1) << 13))
enum {
    WG_REKEY_AFTER_TIME = 120000,
    WG_REJECT_AFTER_TIME = 180000,
    WG_REKEY_ATTEMPT_TIME = 90000,
    WG_REKEY_TIMEOUT = 5000,
    WG_KEEPALIVE_TIMEOUT = 10000,
    WG_COOKIE_LIFE = 120000,   /* a cookie from a reply is used this long */
    WG_JITTER = 334,           /* up to 333 ms added to a timed initiation */
    WG_FLOOD = 20,             /* initiations consumed at most every 20 ms */
};

enum {
    WG_INITIATION = 1, WG_RESPONSE = 2, WG_COOKIE = 3, WG_DATA = 4,
    WG_INITIATION_SIZE = 148, WG_RESPONSE_SIZE = 92, WG_COOKIE_SIZE = 64,
    WG_HEAD = 16, /* data message header before the payload */
    WG_TAIL = 15 + 16, /* padding to 16 bytes and the tag after it */
    WG_WINDOW = 128,   /* replay window in counters */
};

/* Why wg_receive refused a datagram, or what a handshake ended in. */
typedef enum {
    WG_OK = 0,
    WG_DROP_SIZE = -1,     /* not one of the four lengths or types */
    WG_DROP_MAC = -2,      /* mac1 is wrong */
    WG_DROP_BUSY = -3,     /* a handshake computation is already running */
    WG_DROP_INDEX = -4,    /* no session or handshake under that index */
    WG_DROP_PEER = -5,     /* the static key is not the peer's, or it does not decrypt */
    WG_DROP_REPLAY = -6,   /* a timestamp no newer than the greatest seen */
    WG_DROP_AUTH = -7,     /* a payload or the empty response does not decrypt */
    WG_DROP_COUNTER = -8,  /* a counter already seen, behind the window or exhausted */
    WG_DROP_EXPIRED = -9,  /* the session is older than Reject-After-Time */
    WG_DROP_FLOOD = -10,   /* an initiation within WG_FLOOD ms of the last one consumed */
    WG_DROP_POINT = -11,   /* an ephemeral key that gives an all-zero shared secret */
} wg_result_t;

typedef struct {
    /* One datagram to the endpoint. */
    void (*send)(void *context, const uint8_t *data, size_t size);
    void (*random)(void *out, size_t size);
    /* Microseconds since 1970 for TAI64N. */
    int64_t (*utc_us)(void);
    void *context;
} wg_ops_t;

typedef struct {
    uint8_t send[32], receive[32];
    uint64_t sent; /* the next counter to send */
    uint64_t top;  /* one past the highest counter received */
    uint32_t window[WG_WINDOW / 32];
    uint32_t local, remote; /* our index and the peer's */
    uint32_t born;
    bool valid, initiator;
} wg_keypair_t;

typedef struct {
    wg_ops_t ops;
    uint8_t secret[32], public_key[32], peer[32], psk[32], ss[32];
    /* The handshake in progress. */
    uint8_t ck[32], h[32], e[32], remote_e[32];
    uint32_t hs_local, hs_remote;
    uint8_t scratch[96];
    tls_ladder_t job;
    uint8_t work;     /* the stage the ladder runs for, 0 when idle */
    bool waiting;     /* an initiation is out and its response not yet in */
    wg_keypair_t current, previous, next;
    uint8_t cookie[16], last_mac1[16];
    uint32_t cookie_at, last_mac1_index;
    bool cookie_valid;
    uint8_t greatest[12]; /* the newest timestamp the peer sent */
    int64_t last_stamp;
    /* Timers: each runs while its flag is set. */
    uint32_t retry_at, attempt_start, keepalive_at, new_handshake_at, persist_at, zero_at;
    uint32_t last_initiation, last_consumed;
    bool retry_on, keepalive_on, new_handshake_on, persist_on, zero_on, sent_initiation, consumed;
    bool wanted; /* data wants a session: initiate when allowed */
    bool ready;  /* our public key and the static-static secret are known */
    uint16_t keepalive; /* PersistentKeepalive in seconds, 0 for none */
    int8_t last_result; /* how the last stepped handshake check ended */
    uint32_t handshakes, now;
} wg_t;

/* Keys are 32 raw bytes. psk may be NULL. Takes copies; wipe the caller's.
 * The setup itself (our public key, the static-static secret) runs on
 * the ladder in wg_tick, then the first initiation goes out. */
void wg_start(wg_t *w, const wg_ops_t *ops, const uint8_t secret[32], const uint8_t peer[32],
              const uint8_t *psk, uint16_t keepalive, uint32_t now);
/* Wipe every key and stop. */
void wg_stop(wg_t *w);
/* Timers and up to budget ladder steps (510 make one X25519). */
void wg_tick(wg_t *w, uint32_t now, unsigned budget);
/* Milliseconds until wg_tick has work, 0 while the ladder runs. */
uint32_t wg_due(const wg_t *w, uint32_t now);
/* A datagram from the endpoint, changed in place. A data message returns
 * its plaintext size (0 for a keepalive) with *plain at data + WG_HEAD.
 * Handshake messages return WG_OK; their stepped checks end in last_result. */
int wg_receive(wg_t *w, uint32_t now, uint8_t *data, size_t size, uint8_t **plain);
/* Seal size bytes at buf + WG_HEAD in place, with WG_TAIL bytes of room
 * after them. The message size, or 0 with no session to send on: then a
 * handshake starts as soon as the timers allow. */
size_t wg_seal(wg_t *w, uint32_t now, uint8_t *buf, size_t size);
/* Ask for a session: a handshake starts as soon as the timers allow. */
void wg_want(wg_t *w, uint32_t now);
/* A session to send on. */
bool wg_up(const wg_t *w, uint32_t now);

/* XChaCha20-Poly1305 for the cookie reply (draft-irtf-cfrg-xchacha). */
void wg_hchacha(const uint8_t key[32], const uint8_t nonce[16], uint8_t out[32]);
bool wg_xopen(const uint8_t key[32], const uint8_t nonce[24], const uint8_t *aad, size_t aad_size,
              uint8_t *text, size_t size, const uint8_t tag[16]);
void wg_xseal(const uint8_t key[32], const uint8_t nonce[24], const uint8_t *aad, size_t aad_size,
              uint8_t *text, size_t size, uint8_t tag[16]);
/* Standard base64 of a 32-byte key, as in wg0.conf. */
bool wg_key_decode(const char *text, uint8_t out[32]);
