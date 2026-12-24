/* Espressif's Wi-Fi driver on CPU1 from its start to its stop, and what passes
 * between it and CPU0, where air.c stands. Everything goes through two rings,
 * one each way, so no lock is shared and neither CPU waits for the other.
 *
 * No frame lies in a ring, only word of it. A received one stays in the
 * library's own buffer. CPU0 reads it there and hands the address back, and
 * CPU1 frees it. One to send is written by CPU0 into a slot of the lent memory,
 * and is free again when the library has copied it. So the only copies are the
 * library's: out of its three DMA buffers, and into one.
 *
 * What does not fit waits or is lost where the network allows it:
 * - With VN_HELD frames at CPU0 the next ones are dropped, as by a full
 *   network card, and the library keeps two buffers for the keys' frames.
 * - Without a free slot ip/ has to try again.
 * - A search waits for room in the ring and leaves VN_ROOM for the rest, so
 *   that no word of a link can fail to fit. If one ever does, CPU0 sees it in
 *   vh_refused() and gives the driver up. */
#pragma once
#include "ring.h"
#include "wpa/join.h"

enum {
    VN_RING = 2048,             /* bytes each way */
    VN_ROOM = 512,
    VN_HELD = 4,                /* of the library's 6 buffers for received data */
    VN_SLOTS = 4,
    VN_FRAME = 1514,            /* the longest, IP_FRAME of ip/ip.h */
    VN_SLOT = 1520,
    VN_STACK = 5120,            /* of vn_task */
    VN_BEAT_MS = 250,           /* between two beats, at most */
    VN_GOODBYE_MS = 200,        /* for the end of a link before a stop */
    VN_NAME = 32, VN_PASSWORD = 64,
};

/* ---- What goes to CPU1. The first octet says which. */

enum { VN_LOOK = 1, VN_JOIN, VN_LEAVE, VN_SEND, VN_BACK };

typedef struct {
    uint8_t kind, turn;         /* VN_LOOK or VN_LEAVE. The turn comes back with what follows from it. */
} vn_ask_t;
typedef struct {
    uint8_t kind, turn;         /* VN_JOIN */
    uint8_t least;              /* VS_OPEN, VS_WPA2 or VS_WPA3 */
    uint8_t channel;            /* where to look first, 0 for the strongest of all */
    uint8_t size;
    uint8_t name[VN_NAME];
    char password[VN_PASSWORD + 1];
} vn_join_t;
typedef struct {
    uint8_t kind, slot;         /* VN_SEND */
    uint16_t size;
} vn_send_t;
/* VN_BACK is the vn_frame_t it came with. */

/* ---- And what comes from it. */

enum { VN_CAME = 1, VN_HEARD, VN_LOOKED, VN_LINK };

typedef struct {
    uint8_t kind;               /* VN_CAME */
    uint16_t size;
    const uint8_t *data;        /* Ethernet, in the library's buffer */
    void *buffer;
} vn_frame_t;
typedef struct {
    uint8_t kind, turn;         /* VN_HEARD, one access point of a search */
    uint8_t channel;
    int8_t rssi;
    uint8_t auth, pairwise, group;      /* Espressif's wifi_auth_mode_t and wifi_cipher_type_t */
    uint8_t bssid[6], size, name[VN_NAME];
    char country[2];            /* or zeros */
} vn_heard_t;
typedef struct {
    uint8_t kind, turn;         /* VN_LOOKED */
    bool whole;                 /* every channel was heard */
} vn_looked_t;
typedef struct {
    uint8_t kind, turn;         /* VN_LINK, the turn of its VN_JOIN */
    bool up, wpa3, only;        /* only: the access point no longer takes WPA2 */
    uint8_t why, reason;        /* of an end, as in vs_link_t */
    uint8_t channel, bssid[6];
} vn_link_t;

/* ---- CPU0 */

typedef enum { VN_OFF, VN_STARTING, VN_ON, VN_STOPPING, VN_FAILED } vn_state_t;

typedef struct {
    volatile uint8_t state;     /* vn_state_t */
    volatile uint32_t beat;     /* moves while CPU1 can still work */
    volatile int8_t rssi;       /* of the link, dBm, 0 until it is known */
    /* Since the start. */
    volatile uint32_t dropped;  /* received frames that found no room */
    volatile uint32_t unsent;   /* frames that the library did not take */
    /* Bytes of the driver's heap that are free, the fewest so far, and requests
     * that did not fit. Then the part of the fullest stack that nobody used,
     * and the priority of its task. */
    volatile uint32_t free, least, refused, stack, task;
} vn_facts_t;
extern vn_facts_t vn_facts;

extern vh_ring_t vn_to, vn_from;
/* Whether the library has yet to copy a slot. CPU0 sets it before VN_SEND, CPU1
 * clears it afterwards. */
extern uint32_t vn_busy[VN_SLOTS];

/* Takes the slots and the rings from the start of `memory` and says how much
 * that was. With CPU1 in its reset. */
size_t vn_open(uint8_t *memory);
uint8_t *vn_slot(unsigned slot);
/* Tells CPU1 that vn_to has something. */
void vn_kick(void);
/* Asks for the stop, which has happened when the state is VN_OFF. Until then
 * received frames have to be handed back. */
void vn_close(void);

/* ---- CPU1 */

/* A task with VN_STACK and a priority below those of the library. Starts the
 * driver, serves it until vn_close(), and stops it. */
void vn_task(void *unused);
