/* Transmit side of the ESP32-S3 Wi-Fi MAC: one hardware queue, b/g
 * rates, acknowledgements, bounded retries and automatic ACK.
 *
 * It exists only in a build with -DWIFI_MAC_TRANSMIT=1. Without it this
 * header declares nothing, mac_tx.c is empty and the receive driver in
 * mac.c refuses to send.
 *
 * With it, nothing is written to a transmit register, and automatic ACK
 * stays off, until wifi_tx_arm() opens a run with limits on frames,
 * frames per second and time. Each attempt also asks the PHY for its
 * output power and is refused if the PHY does not know it.
 *
 * The code has run against a model only. Facts, sources and evidence
 * levels are in ../radio/notes/wifi-mac.md, sections 4, 5, 8 and 13. */
#pragma once
#ifndef WIFI_MAC_TRANSMIT
#define WIFI_MAC_TRANSMIT 0
#endif
/* A lab build keeps low ceilings. -DWIFI_TX_PRODUCT=1 gives a run those of the
 * product: more attempts, shorter runs, and a limit on the time on the air. */
#ifndef WIFI_TX_PRODUCT
#define WIFI_TX_PRODUCT 0
#endif
#if WIFI_MAC_TRANSMIT
#include "frame.h"
#include "mac.h"

enum {
    WIFI_TX_SLOTS_MAX = 4,
    /* Bytes per frame buffer: the frame and four for the FCS. */
    WIFI_TX_BUFFER = (WIFI_FRAME_MAX + 4 + 3) & ~3,
    WIFI_TX_TRIES = 7,          /* most attempts per frame */
    WIFI_TX_LIFETIME = 200,     /* ms from send() until a frame is dropped */
    WIFI_TX_DEADLINE = 60,      /* ms for the hardware to report one attempt */

    /* Ceilings for a run. An attempt that is repeated counts again. */
#if WIFI_TX_PRODUCT
    WIFI_TX_PER_SECOND = 400,
    WIFI_TX_PER_RUN = 4000,
    WIFI_TX_RUN_MS = 10000,
    /* What the attempts begun in any 1000 ms may take on the air together, also
     * across runs. Acknowledgements are not in it: the hardware sends them. */
    WIFI_TX_AIR_US = 200000,
    /* Both limits for a second are kept in spans of time. The last 21 cover any
     * 1000 ms, and at most 50 ms more. */
    WIFI_TX_SPAN_MS = 50,
    WIFI_TX_SPANS = 1000 / WIFI_TX_SPAN_MS + 1,
    WIFI_TX_AIR_UNIT = 4,       /* us in one count of wifi_tx_span_t.air */
#else
    WIFI_TX_PER_SECOND = 50,
    WIFI_TX_PER_RUN = 2000,
    WIFI_TX_RUN_MS = 600000,
#endif
    WIFI_TX_POWER_CEILING = 32, /* quarter dBm: 8 dBm */
    WIFI_TX_NO_POWER = -1000,   /* the PHY does not vouch for its power */
};

/* Rate codes the driver accepts (wifi_phy_rate_t in ESP-IDF). */
enum {
    WIFI_RATE_1M = 0x0, WIFI_RATE_2M = 0x1, WIFI_RATE_5M5 = 0x2, WIFI_RATE_11M = 0x3,
    WIFI_RATE_6M = 0xb, WIFI_RATE_9M = 0xf, WIFI_RATE_12M = 0xa, WIFI_RATE_18M = 0xe,
    WIFI_RATE_24M = 0x9, WIFI_RATE_36M = 0xd, WIFI_RATE_48M = 0x8, WIFI_RATE_54M = 0xc,
};

typedef struct {
    /* The output power now set in the PHY for this channel and rate, in
     * quarter dBm, or WIFI_TX_NO_POWER. Called with the context of
     * wifi_mac_config_t before every attempt, and on every poll while
     * automatic ACK is wanted. NULL refuses every frame. */
    int (*power)(void *context, unsigned channel, unsigned rate);
    /* The most the caller allows, up to WIFI_TX_POWER_CEILING. */
    int power_cap;
    /* Busy wait, needed to take a frame back. Required. */
    void (*delay_us)(void *context, unsigned us);
    /* Rate for management and group frames and for the last attempts,
     * and rate for unicast data. Zero is 1 Mbps. */
    uint8_t basic, data;
    uint8_t tries;              /* 1 to WIFI_TX_TRIES */
} wifi_tx_config_t;

typedef struct {
    uint16_t frames, per_second; /* attempts */
    uint32_t milliseconds;
} wifi_tx_run_t;

typedef struct {
    uint32_t attempts;  /* given to the hardware */
    uint32_t sent;      /* acknowledged, or group frames that left */
    uint32_t no_ack;    /* attempts without an ACK */
    uint32_t collisions;
    uint32_t timeouts;  /* attempts the hardware or the deadline gave up */
    uint32_t errors;    /* other results */
    uint32_t failed;    /* frames dropped after their last attempt */
    uint32_t expired;   /* frames dropped for their age */
    uint32_t refused;   /* frames dropped for power or at the end of a run */
    uint32_t busy;      /* send() with every buffer in use */
    uint32_t stray;     /* completions that belong to no frame */
    uint32_t stuck;     /* the hardware never gave a frame back */
} wifi_tx_stats_t;

typedef struct {
    uint32_t queued;    /* ms */
    uint16_t size;
    uint8_t channel, tries;
    bool respond;       /* automatic ACK while this frame is sent */
} wifi_tx_slot_t;

#if WIFI_TX_PRODUCT
typedef struct {
    uint16_t attempts, air;
} wifi_tx_span_t;
#endif

typedef struct {
    wifi_mac_t *mac;
    wifi_tx_config_t config;
    wifi_mac_desc_t *desc;
    uint8_t *buffers;
    wifi_tx_slot_t slot[WIFI_TX_SLOTS_MAX];
    uint8_t slots, head, used;
    uint8_t channel;        /* wanted, once earlier frames are done */
    uint8_t own[6];
    bool have_own;
    bool respond;           /* wanted automatic ACK */
    bool responding;        /* automatic ACK as set in the hardware */
    bool armed, flying, late, broken;
    uint16_t window;        /* contention window, 2^n - 1 */
    uint32_t started;       /* ms of the attempt in the hardware */
    wifi_tx_run_t run;
    uint32_t opened, used_frames;
#if WIFI_TX_PRODUCT
    uint32_t span_began;    /* ms, of the current span */
    uint8_t span_at;
    wifi_tx_span_t span[WIFI_TX_SPANS];
#else
    uint32_t stamp[WIFI_TX_PER_SECOND]; /* times of the last attempts */
#endif
    wifi_tx_stats_t stats;
} wifi_tx_t;

#define WIFI_TX_BUFFERS(slots) ((slots) * WIFI_TX_BUFFER)

/* Prepare the transmit half of a started MAC. It writes no register.
 * `desc` holds `slots` descriptors (1 to 4) and `buffers`
 * WIFI_TX_BUFFERS(slots) bytes, 4-byte aligned, both in DRAM 0x3fc00000
 * to 0x3fcfffff. False on bad arguments. */
bool wifi_tx_start(wifi_tx_t *t, wifi_mac_t *mac, const wifi_tx_config_t *config,
                   wifi_mac_desc_t *desc, uint8_t *buffers, unsigned slots);
/* Open a run. False if a limit is zero or above its ceiling, a run is
 * open, there is no power hook, or the hardware is stuck. */
bool wifi_tx_arm(wifi_tx_t *t, const wifi_tx_run_t *run);
/* Count the attempts and the time of an open run from zero again, so that it
 * goes on. Frames that wait stay, and so do the limits for a second. False if
 * no run is open or the open one is used up. */
bool wifi_tx_renew(wifi_tx_t *t);
/* What one attempt takes on the air in us, preamble included, `length` with
 * the FCS. */
unsigned wifi_tx_airtime(unsigned rate, unsigned length);
/* Close the run now: take back or wait out the frame in the hardware,
 * drop the rest, turn automatic ACK off. Blocks for one frame at most,
 * about 20 ms. Call it before wifi_mac_stop or wifi_mac_start. */
void wifi_tx_disarm(wifi_tx_t *t);
/* Handle at most `budget` received frames, then finish and start ours.
 * Replaces wifi_mac_poll. */
unsigned wifi_tx_poll(wifi_tx_t *t, unsigned budget);
/* Fill a station driver that sends. install_key is NULL: CCMP stays in
 * software. */
void wifi_tx_driver(wifi_tx_t *t, wifi_driver_t *driver);
#endif
