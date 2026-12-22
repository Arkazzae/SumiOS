/* The boundary between the link layer (ll.c) and a radio driver for the
 * Bluetooth LE core. It has no register names. The driver, peripheral.c,
 * exists only in host tests so far. It runs one event at a time: either one advertising
 * PDU with its response window, or one connection event with all of its
 * packets. Software cannot act inside an event, because 150 us (T_IFS)
 * separate two packets.
 *
 * What the driver or the core does inside an event, and the evidence in
 * ../radio/notes/ble.md:
 *
 * - CRC, whitening and access address matching: hardware [static].
 * - Starting on time and holding T_IFS: hardware [static], [hypothesis].
 * - Separate switches for encrypting and decrypting, a session key and an
 *   IV per link: hardware [static]. The cipher itself and its packet
 *   counters: hardware [hypothesis].
 * - SN, NESN, retransmission and refusing a packet when no buffer is
 *   free: hardware. Only the bits' names are known [external].
 *
 * What the link layer does, because nothing shows that the core can:
 * channel selection, window widening, latency and all control PDUs.
 *
 * Time is the driver's clock in microseconds. It wraps at 2^32. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The longest data PDU payload we accept, 27 to 251 octets. */
#ifndef BLE_RADIO_OCTETS
#define BLE_RADIO_OCTETS 27
#endif

enum {
    BLE_RADIO_TX = 11, /* PDUs offered in one event, at most. */
    BLE_RADIO_RX = 4,  /* Receive buffers. A power of two. */
    /* A receive buffer: two header octets and a payload with its MIC. A
     * CONNECT_IND has 34 octets of payload, a legacy PDU at most 37.
     * Rounded up so every buffer starts on a word. */
    BLE_RADIO_SLOT = (2 + (BLE_RADIO_OCTETS + 4 > 37 ? BLE_RADIO_OCTETS + 4 : 37) + 3) & ~3,
};

/* Link state that outlives an event. The link layer writes it only while
 * no event is programmed. The driver advances it during an event. */
typedef struct {
    uint8_t sn, nesn;       /* transmitSeqNum and nextExpectedSeqNum, 0 or 1. */
    /* The last PDU sent and not acknowledged: 0 none, 1 an empty one, 2 the
     * first of tx. It goes first in the next event too: a new PDU with the
     * sequence number of a lost acknowledgement would be thrown away. */
    uint8_t last;
    bool encrypt, decrypt;  /* PDUs we send, PDUs we receive. Never empty PDUs. */
    uint8_t key[16];        /* Session key, FIPS 197 byte order. */
    uint8_t iv[8];          /* Octets 5 to 12 of the CCM nonce. */
    uint64_t sent, received; /* 39-bit packet counters, one per direction. */
} ble_radio_link_t;

typedef enum {
    BLE_RADIO_ADVERTISE = 1,
    BLE_RADIO_CONNECTION,
} ble_radio_kind_t;

/* One event. It and every buffer it names stay valid and unchanged until
 * ble_ll_done() or a successful cancel().
 *
 * PDUs are a header octet, a length octet and the payload. In a
 * connection the driver fills in NESN, SN and MD, adds the MIC to a PDU
 * it encrypts and removes it from one it decrypts; lengths here never
 * count a MIC. */
typedef struct {
    uint8_t kind;
    uint8_t channel;   /* Channel index 0 to 39, not the RF channel. */
    uint32_t access;   /* Access address. */
    uint32_t crc_init; /* 24 bits. */
    /* Advertising: when the PDU starts. Connection: when to start
     * listening. The first packet's preamble starts at most `window` us
     * later. */
    uint32_t start, window;
    /* Connection: no packet may end later than this after the anchor. */
    uint32_t limit;
    /* Advertising: tx[0] is sent. A SCAN_REQ to its AdvA is answered with
     * tx[1]. Connection: sent in order, each until acknowledged; an empty
     * PDU when none is left. MD is set while another one follows. */
    const uint8_t *tx[BLE_RADIO_TX];
    uint8_t tx_count;
    /* Buffers of BLE_RADIO_SLOT octets for received PDUs, in order. With
     * none left the driver keeps NESN, so the peer sends again. */
    uint8_t *rx[BLE_RADIO_RX];
    uint8_t rx_count;
    ble_radio_link_t *link; /* Connection only. */
} ble_radio_event_t;

typedef struct {
    bool missed;    /* The event could not run: too late, or preempted. */
    bool synced;    /* The access address was seen, whatever the CRC. */
    /* A packet had a good CRC. Without synced the time of the first one is
     * not known: every buffer was full, or the core had it before and did
     * not report it. */
    bool valid;
    bool confirmed; /* The peer acknowledged a PDU of ours, empty or not. */
    bool mic_failed; /* A PDU did not decrypt. The event ended there. */
    /* Connection: the start of the first packet's preamble (the anchor
     * point). Advertising: the end of the received PDU's packet. */
    uint32_t time;
    uint8_t acked;    /* PDUs from tx that the peer acknowledged. */
    /* PDUs stored in rx: good CRC, new, not empty and decrypted.
     * Advertising: at most one PDU, a SCAN_REQ need not be reported. */
    uint8_t received;
} ble_radio_result_t;

typedef struct {
    void *context;
    uint16_t ppm;  /* Our clock's worst error between events. */
    uint16_t lead; /* us from start() to the earliest event it can still run. */
    uint32_t (*now)(void *context);
    /* Programs the next event. Exactly one ble_ll_done() follows, from the
     * interrupt and never from inside this call, unless it is cancelled. */
    void (*start)(void *context, const ble_radio_event_t *event);
    /* Without wait: true if the event had not begun; it is gone and no
     * ble_ll_done() follows. False leaves it alone. With wait: also ends a
     * running event, returns true once the core is idle. Only advertising
     * events are cancelled with wait. */
    bool (*cancel)(void *context, bool wait);
    /* Holds back the interrupt that calls ble_ll_done(). Never nested. */
    void (*lock)(void *context);
    void (*unlock)(void *context);
    /* From the interrupt or under lock(): ble_ll_poll() has work. Must only
     * wake something. */
    void (*notify)(void *context);
} ble_radio_t;
