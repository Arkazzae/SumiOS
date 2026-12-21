/* SAE, the WPA3-Personal handshake (IEEE 802.11-2020 12.4), for a station
 * and group 19 (P-256 with SHA-256). Pure logic: the station builds and
 * parses the frames around it and keeps the time.
 *
 *   begin, step until true          own commit ready
 *   peer(commit), step until true   PMK, PMKID and own confirm ready
 *   confirm, verify                 the peer knows the password */
#pragma once
#include "../crypto/ec.h"
#include "../crypto/ec_map.h"
#include <stdbool.h>
#include <stdint.h>

enum {
    WIFI_SAE_GROUP = 19,
    WIFI_SAE_COMMIT = 32 + 64,  /* scalar and element, after the group */
    WIFI_SAE_CONFIRM = 2 + 32,  /* send-confirm counter and tag */
    WIFI_SAE_ROUNDS = 40,       /* hunting and pecking always runs them all */
    WIFI_SAE_TOKEN_MAX = 254,
};

typedef enum {
    WIFI_SAE_IDLE,
    WIFI_SAE_ELEMENT,    /* computing the password element */
    WIFI_SAE_OWN,        /* computing our commit */
    WIFI_SAE_COMMITTED,  /* waiting for the peer's commit */
    WIFI_SAE_FIRST,      /* computing the shared secret, two products */
    WIFI_SAE_SECOND,
    WIFI_SAE_CONFIRMED,  /* the keys are there, the peer is not proven */
    WIFI_SAE_ACCEPTED,
    WIFI_SAE_FAILED,
} wifi_sae_stage_t;

typedef struct {
    union {
        ec_job_t job;
        ec_map_t map;
    };
    ec_point_t pwe;
    const char *password;      /* the caller's, for ELEMENT only */
    uint8_t seed[32];          /* pwd-seed of this round, or of hash-to-element */
    uint8_t rand[32], mask[32];
    uint8_t own[WIFI_SAE_COMMIT], peer[WIFI_SAE_COMMIT];
    uint8_t kck[32], pmk[32], pmkid[16];
    uint8_t macs[12];          /* the greater address first */
    uint32_t found, odd;       /* masks and parities, secret */
    uint16_t sent;             /* send-confirm */
    uint8_t stage, round;
    bool h2e;
    uint8_t token_size;
    uint8_t token[WIFI_SAE_TOKEN_MAX];
} wifi_sae_t;

/* `seed` is 64 fresh random octets. False if they are not a usable pair of
 * secrets: draw again. The password must stay where it is until the first
 * step that returns true. */
bool wifi_sae_begin(wifi_sae_t *s, const char *password, const uint8_t *ssid, unsigned ssid_size,
                    const uint8_t own[6], const uint8_t peer[6], bool h2e, const uint8_t seed[64]);
/* Spends about `budget` 32-bit multiply-adds. True once the stage waits
 * for something else, also when it has failed. */
bool wifi_sae_step(wifi_sae_t *s, unsigned budget);
/* The peer's scalar and element. False, and nothing changes, if they are
 * our own reflected, out of range or not on the curve. */
bool wifi_sae_peer(wifi_sae_t *s, const uint8_t commit[WIFI_SAE_COMMIT]);
/* Our confirm, with a new counter each time. */
void wifi_sae_confirm(wifi_sae_t *s, uint8_t out[WIFI_SAE_CONFIRM]);
bool wifi_sae_verify(wifi_sae_t *s, const uint8_t confirm[WIFI_SAE_CONFIRM]);
