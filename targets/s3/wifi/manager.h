/* From a saved network to a link the services can use. The manager owns
 * the radio: it turns it on when a service asks, looks for networks,
 * joins the strongest known one, asks for an address and a time, and
 * turns the radio off when nobody needs it.
 *
 * Its rules, limits and stored bytes are those of components/radio in the
 * release firmware. Every call runs on the scheduler's stack or on a
 * service fiber. Nothing blocks. Do not call it from an interrupt.
 *
 * The station, the frame buffers and the driver's ring live in memory that
 * somebody lends (s3_wifi_lend). With nothing lent the radio cannot start
 * and requests fail with LINK_NO_MEMORY.
 *
 * station.h and the release's radio/radio.h use the same names for
 * different things. This header can be included next to either. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "driver.h"
#include "../scheduler.h"
#include "../vendor/on.h"
#include "shell/link.h"

enum {
    S3_WIFI_LINGER = 30000,     /* ms the radio stays on after the last user */
    S3_WIFI_STEP = 10000,       /* ms for an address or the time */
#if S3_VENDOR_ON
    S3_WIFI_ADDRESS = 20000,    /* ms for an address: DHCP asks after 0, 1, 3, 7 and 15 s */
#else
    S3_WIFI_ADDRESS = S3_WIFI_STEP,
#endif
    S3_WIFI_DWELL = 120,        /* ms a search listens on each channel */
    S3_WIFI_DAY = 86400000,     /* ms between two settings of the clock */
    S3_WIFI_HOUR = 3600000,     /* ms before a failed daily attempt repeats */
    S3_WIFI_BACKOFF = 2000,     /* ms before the first reconnection, doubled */
    S3_WIFI_BACKOFF_MAX = 64000,
};

/* What the manager needs from the radio driver. Every call gets
 * driver.context and runs on the scheduler's stack. */
typedef struct {
    wifi_driver_t driver;
    uint8_t mac[6];
    size_t memory; /* bytes of DMA-capable RAM that start() needs */
    /* Power and calibrate the radio. `memory` is 16-byte aligned and stays
     * the driver's until stop(). 1 when it is on, 0 to be called again on
     * the next turn, -1 when it failed and is off. */
    int (*start)(void *context, void *memory, size_t size);
    /* Let the frame in flight leave, then turn the radio off. Nothing may
     * touch the memory after it returns. Also called to abandon a start. */
    void (*stop)(void *context);
    /* The link_reason_t of the start that just returned -1. May be NULL:
     * then it is LINK_NOT_STARTED. */
    uint8_t (*why)(void *context);
    /* Hand at most `budget` received frames to s3_wifi_receive. Returns
     * how many were taken from the ring, also those it dropped. */
    unsigned (*poll)(void *context, unsigned budget);
    /* True when send() can take a frame. While it is false the manager
     * neither polls nor sends, so a frame given to send() stays as it is
     * and the driver may transmit it from where it lies. The one exception
     * is a goodbye, which set_channel(), send() and stop() may follow at
     * once: they must wait for the frame or drop it. */
    bool (*ready)(void *context);
} s3_wifi_radio_t;

/* Every frame the driver received, from inside poll(). See driver.h for
 * the arguments. */
void s3_wifi_receive(const uint8_t *frame, unsigned size, int rssi, unsigned channel,
                     bool decrypted);

/* Read the switches and the names of the known networks from the store.
 * The manager keeps `links->wifi` and `links->synced` up to date, on its
 * own turns and inside the calls below. The radio stays off. */
void s3_wifi_start(const s3_wifi_radio_t *radio, link_t *links, uint32_t now);

/* Bytes to lend for a radio to start. */
size_t s3_wifi_need(void);
/* Lend memory until s3_wifi_recall. Too little is ignored. What failed
 * only for lack of memory is tried again if a service still waits. */
void s3_wifi_lend(void *base, size_t size);
/* Take the memory back, at once and always. A connection says goodbye and
 * ends, a search or join is dropped, and every key and password in the
 * memory is wiped. Never from a fiber or a driver call. */
void s3_wifi_recall(void);

#if S3_WIFI_TX || S3_VENDOR_ON
/* The radio stopped working while it was on. It is turned off and that counts as
 * a start that failed: a service that waits gets another one after 2 seconds,
 * then 4 and up to 64. Never from a fiber or a driver call. */
void s3_wifi_broken(void);
#endif

/* One scheduler turn, when it is due (UINT32_MAX for never), and a task
 * armed for it. Arm after every pass of the loop, like svc_net_arm. */
void s3_wifi_run(uint32_t now);
uint32_t s3_wifi_due(uint32_t now);
void s3_wifi_arm(s3_task_t *task, uint32_t now);

/* Counted. A service holds the radio while it uses the network. */
void s3_wifi_hold(void);
void s3_wifi_release(void);
unsigned s3_wifi_holds(void);

/* The shell's requests about Wi-Fi and the network clock: LINK_SCAN,
 * LINK_JOIN, LINK_STOP, LINK_FORGET, LINK_WIFI and LINK_SYNC. False for
 * any other. The password is wiped in either case. LINK_WIFI may stop the
 * radio, so never call this from a fiber. */
bool s3_wifi_ask(link_request_t *request);
/* The networks it knows, for the Portal. The first is the one that was
 * connected last. False past the end. */
bool s3_wifi_known(unsigned i, link_name_t *name, bool *locked);
/* Remember a network without joining it, or a new password for one it knows,
 * which is "" for an open one. A new one goes to the end of the list, and a
 * ninth is refused. The store comes first: whatever is not S3_WIFI_KEPT has
 * changed nothing. A connection stays and nothing is sent. */
typedef enum {
    S3_WIFI_KEPT,
    S3_WIFI_BAD,     /* no name or password that can be one, or nothing to forget */
    S3_WIFI_FULL,    /* eight already */
    S3_WIFI_UNSAVED, /* the store took no more */
} s3_wifi_kept_t;
s3_wifi_kept_t s3_wifi_remember(const link_name_t *name, const char *password);
/* As LINK_FORGET, which leaves the network if it is the one in use, but only
 * once the store has let it go. */
s3_wifi_kept_t s3_wifi_forget(const link_name_t *name);
/* Right after the start: stay off until the next one, whatever the stored
 * switch says. It writes nothing. */
void s3_wifi_keep_off(void);
/* The switches, kept under the release's names in the store. */
bool s3_wifi_allowed(void);
bool s3_wifi_automatic(void);
void s3_wifi_clock(bool automatic);
/* Whether the device is in use. The daily connection waits for it. */
void s3_wifi_awake(bool awake);

/* True once after `links` changed: call shell_link. */
bool s3_wifi_changed(void);
/* True once after a network was joined or tried whose security this
 * station does not support. The shell has no reason for it, so the state
 * says LINK_OUT_OF_REACH: show TEXT_NETWORK_REFUSED. */
bool s3_wifi_refused(void);
/* True once after the store had no room for a network or a switch. */
bool s3_wifi_unsaved(void);
/* 1 to 3 while connected, else 0, for the status bar. */
uint8_t s3_wifi_bars(void);
/* Changes with the state, for wifi_facts in svc/system.c. */
uint32_t s3_wifi_version(void);
/* link_state_t, link_reason_t in LINK_FAILED, and the joins begun. */
uint8_t s3_wifi_state(void);
uint8_t s3_wifi_reason(void);
uint8_t s3_wifi_joins(void);

/* What an access point says about itself. S3_WIFI_OTHER is enterprise and
 * whatever this list has no word for. */
enum { S3_WIFI_OPEN, S3_WIFI_WEP, S3_WIFI_WPA, S3_WIFI_WPA2, S3_WIFI_WPA3, S3_WIFI_OTHER };
typedef struct {
    link_name_t name; /* Any bytes, as they came over the air. */
    uint8_t channel, security;
    int8_t rssi;      /* dBm, -127 to 0 */
} s3_wifi_net_t;
/* The network in LINK_ONLINE, else false. */
bool s3_wifi_joined(s3_wifi_net_t *out);
/* From a request for a search, LINK_SCAN, until it ended or came to nothing,
 * and while the manager searches for itself. */
bool s3_wifi_searching(void);
/* Whether the last search heard every channel. Only then the two calls below
 * have an answer, until the next search begins or the memory goes. */
bool s3_wifi_searched(void);
/* The names it heard, each with its strongest access point, strongest
 * first. False past the last. */
bool s3_wifi_near(unsigned i, s3_wifi_net_t *out);
/* The strongest access point of a channel, 1 to 13, without its name: it may
 * have none, or a line of s3_wifi_near on another channel. */
bool s3_wifi_loudest(unsigned channel, s3_wifi_net_t *out);
