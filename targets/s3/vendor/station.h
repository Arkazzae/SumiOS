/* The closed Wi-Fi driver as a station. So far it can start, look for
 * networks once without sending, and stop. Joining is in wpa/join.h and in
 * builds with S3_VENDOR_JOIN. All of it runs in a task on CPU1.
 *
 * Names and addresses never leave this file: a network is a channel and a
 * level. */
#pragma once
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
    VS_ON, VS_SCAN, VS_WAIT, VS_LIST, VS_STOP, VS_DEINIT,
};
typedef struct {
    volatile uint8_t step;
    int32_t error;              /* the library's, of that step */
    uint32_t crypto;            /* calls for cryptography, which is not there yet */
} vs_facts_t;
extern vs_facts_t vs_facts;

/* After vk_run and with a heap. False: vs_facts has the reason, and vs_stop()
 * may still be called. */
bool vs_start(void);
/* Listens `ms` on every channel from 1 to 13. */
bool vs_scan(uint32_t ms, vs_scan_t *out);
bool vs_stop(void);
