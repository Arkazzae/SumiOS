/* The closed Wi-Fi driver as a station: its start, its search for networks and
 * its stop. Joining is in wpa/join.h and in builds with S3_VENDOR_JOIN. All of
 * it runs in a task on CPU1. */
#pragma once
#include "wifi_abi.h"
#include <stdbool.h>
#include <stdint.h>

enum { VS_CHANNELS = 13, VS_MOST = 64 };    /* the strongest networks */

typedef struct {
    uint16_t found[VS_CHANNELS + 1];    /* by channel, 0 for any other */
    int8_t best[VS_CHANNELS + 1];       /* dBm, 0 without a network */
    uint16_t total;
} vs_scan_t;

/* Where it is, or where it went wrong. */
enum {
    VS_OFF, VS_SUPPLY, VS_INIT, VS_HOOKS, VS_STORAGE, VS_MODE, VS_COUNTRY, VS_START, VS_AWAKE,
    VS_ON, VS_SCAN, VS_WAIT, VS_LIST, VS_STOP, VS_DEINIT, VS_POWER,
};
typedef struct {
    volatile uint8_t step;
    int32_t error;              /* the library's, of that step */
    uint32_t crypto;            /* calls for cryptography, which is not there yet */
    volatile int8_t power;      /* the most it sends with, as the library says it, quarter dBm */
} vs_facts_t;
extern vs_facts_t vs_facts;

/* After vk_run and with a heap. False: vs_facts has the reason, and vs_stop()
 * may still be called. */
bool vs_start(void);
/* Listens `ms` on every channel from 1 to 13, without sending, and counts.
 * Names and addresses stay behind. */
bool vs_scan(uint32_t ms, vs_scan_t *out);
bool vs_stop(void);

/* The same search in steps, for a task that has other work. It may ask on each
 * channel who is there, and keeps a link that is up. */
bool vs_look(uint32_t ms, bool ask);
bool vs_looked(void);           /* it is over */
/* The access points it heard, one after the other. The library forgets each. */
bool vs_next(wa_ap_t *ap);
void vs_look_stop(void);        /* or the end of the list */

/* Called after every event of the library, in its task. May be NULL. */
extern void (*vs_told)(void);
