/* Espressif's libnet80211.a as the supplicant sees it: a station's part of
 * 802.11 without a radio. Written after what the library's code does, not
 * after its name: which hook it calls when, with what, and which of its own
 * functions the supplicant calls back. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The test's side of it. */
void library_sent(const uint8_t *frame, size_t size);
void library_key(bool pairwise, unsigned alg, unsigned id, const uint8_t *key, size_t size, const uint8_t *seq);
void library_event(int32_t id, const void *data, size_t size);
/* Its log line on a new state of the link: "init", "auth", "assoc", "run". */
void library_state(const char *from, const char *to, unsigned code);
void library_delivered(const uint8_t *ether, size_t size);

/* After the supplicant has registered, and before it goes. */
bool library_start(const uint8_t mac[6]);
void library_stop(void);
/* A frame of 802.11 without its checksum. */
void library_receive(const uint8_t *frame, size_t size, int8_t rssi);
/* What the time brings. Called after wpa_spend(). */
void library_run(void);
bool library_send(const uint8_t *ether, size_t size);

/* Message 4 is never acknowledged. */
extern bool library_unheard;
/* It does not look at the security that was asked for. */
extern bool library_careless;
/* The access point said that it needs no WPA2 any more. */
extern bool library_wpa3_only;
