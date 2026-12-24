/* What Espressif's wpa_supplicant needs besides cryptography, and what the
 * driver needs from it. The supplicant itself comes with the libraries
 * (../libs.json); port/ holds the headers of ESP-IDF that it includes. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A mixed network encrypts its broadcasts with TKIP for old devices. It is
 * refused, because TKIP is broken and Wi-Fi 6 forbids it. 1 allows it for the
 * group key alone, and costs no code: the supplicant and the library have it. */
#ifndef WPA_GROUP_TKIP
#define WPA_GROUP_TKIP 0
#endif

typedef struct {
    uint32_t refused;       /* calls for a cipher that is not here */
    uint32_t weak;          /* networks not joined because their security is below what was asked for */
    uint32_t stuck;         /* times the random generator repeated itself */
} wpa_facts_t;
extern wpa_facts_t wpa_facts;

/* The table of the library's init config: 13 words, wa_init_t.crypto. */
struct wpa_crypto_funcs_t;
extern const struct wpa_crypto_funcs_t wpa_crypto;

/* After the library's init and before its deinit. Zero is good. The first gives
 * the library the supplicant's hooks, the second takes them and all memory back. */
int wpa_begin(void);
void wpa_end(void);
/* The weakest security that the next network may have: VS_ of join.h. */
extern uint8_t wpa_least;
/* Whether the network that was chosen last is joined with SAE, and whether it
 * has said that it takes nothing else any more. */
bool wpa_by_sae(void);
bool wpa_only_sae(void);

/* Between port.c and the supplicant. */
void wpa_loop_end(void);
struct wpa_funcs;
int wpa_register(struct wpa_funcs *hooks);
/* Not zero when they differ, in the same time wherever that is. */
int wpa_differ(const void *a, const void *b, size_t size);
