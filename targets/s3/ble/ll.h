/* The link layer of a Bluetooth LE peripheral with one connection (Core
 * Specification Vol 6 Part B), between controller.h above and radio.h
 * below. No heap; all state is one ble_ll_t.
 *
 * It runs in two places. ble_ll_done() runs in the radio interrupt and
 * does everything the link needs to stay up: timing, channels,
 * acknowledgements and control PDUs. ble_ll_poll() runs on the host's
 * task and does what may be slow or calls the host: events, received
 * data, random numbers and the session key. The link survives a task
 * that does not poll for seconds. */
#pragma once
#include "controller.h"
#include "host.h"
#include "on.h"
#include "radio.h"

/* Transmitting is off unless the build asks for it: without this,
 * advertising is refused and no radio event ever starts. */
#ifndef BLE_TRANSMIT
#define BLE_TRANSMIT 0
#endif

enum {
    BLE_LL_HANDLE = 0x0040,
    BLE_LL_OCTETS = 27, /* The longest data PDU we send, and an ACL fragment. */
    BLE_LL_DATA = 8,    /* ACL fragments that can wait. */
    BLE_LL_CONTROL = 3, /* Control PDUs that can wait; one is kept for LL_TERMINATE_IND. */
};
_Static_assert(BLE_LL_DATA + BLE_LL_CONTROL == BLE_RADIO_TX, "transmit list");
_Static_assert(BLE_RADIO_OCTETS >= 27 && BLE_RADIO_OCTETS <= 251, "receive octets");

/* Internal state. Use only the functions below. */
typedef struct {
    /* Everything the radio reads or writes, each buffer on a word. Kept
     * together so that one stretch of memory can be mapped for the core. */
    struct {
        uint8_t advertising[40], response[40]; /* ADV_IND and SCAN_RSP. */
        uint8_t rx[BLE_RADIO_RX][BLE_RADIO_SLOT];
        uint8_t data[BLE_LL_DATA][32];         /* ACL fragments to send. */
        uint8_t control[BLE_LL_CONTROL][16];   /* Control PDUs to send. */
    } air __attribute__((aligned(4)));
    ble_radio_event_t event; /* The programmed event. */
    ble_radio_link_t link;

    const ble_radio_t *radio;
    const ble_system_t *system;
    ble_host_t *host;

    uint8_t state;  /* Idle, advertising, connected or closed. */
    bool announce;  /* The host has not heard of the connection yet. */
    uint8_t reason; /* Why the link closed. */

    /* Advertising. */
    uint8_t address[6];
    bool addressed;
    uint8_t channels, next_channel;
    uint32_t advertising_us; /* Between advertising events, before advDelay. */
    uint32_t event_at;    /* Start of this advertising event. */
    uint32_t jitter;      /* xorshift32 for advDelay. */

    /* Connection timing. `anchor` is where event `counter` should start.
     * Until a packet arrives in it, a transmit window follows it. */
    uint32_t anchor, transmit_window;
    uint32_t synced_at; /* The last time taken from the peer's clock. */
    uint32_t heard_at;  /* The last packet with a good CRC. */
    uint32_t interval_us;
    uint16_t counter, interval, latency, timeout;
    uint16_t ppm;       /* Both clocks together. */
    uint16_t ahead;     /* Events that latency passes over before this one. */
    bool established;   /* A packet arrived. */
    bool confirmed;     /* The peer has acknowledged a PDU. */
    bool heard;         /* The last event had a packet with a good CRC. */

    /* Channels. */
    bool second;        /* Channel selection algorithm 2. */
    uint8_t hop, unmapped, map[5];

    /* A change waiting for its instant. */
    uint8_t pending;
    uint16_t instant;
    union {
        uint8_t map[5];
        struct {
            uint8_t window;
            uint16_t offset, interval, latency, timeout;
        } update;
    } next;

    /* Sending: buffer numbers in order, data below BLE_LL_DATA. Control
     * PDUs overtake data, except the first `fixed` entries: those are in
     * the programmed event or, with `sent`, one the peer may have. */
    uint8_t order[BLE_RADIO_TX];
    uint8_t queued, fixed;
    bool sent;
    uint16_t busy;     /* One bit for each buffer in use. */
    bool hold;         /* Encryption is changing: control PDUs only. */
    uint8_t completed; /* Fragments sent, not yet reported to the host. */

    /* Receiving: free-running counts of buffers returned by the task,
     * looked at by the interrupt and filled by the radio. */
    volatile uint8_t taken, parsed, filled;

    /* Control procedures. */
    bool closing, version_sent, phy, update_notice;
    uint32_t closing_at, procedure_at;

    /* Encryption. */
    uint8_t encryption, refused;
    bool refresh;
    uint8_t notice, notice_at; /* Encryption event, and the `taken` it follows. */
    uint8_t rand[8], ediv[2];
    uint8_t diversifier[16], vector[8]; /* SKD, then the session key; IV. */
    uint8_t peer_type, peer[6];
} ble_ll_t;

/* The radio, the system's random source and the host the events go to.
 * Fills in the controller that ble_init() takes. */
void ble_ll_init(ble_ll_t *ll, const ble_radio_t *radio, const ble_system_t *system,
                 ble_host_t *host, ble_controller_t *controller);
/* From the radio interrupt: the programmed event is over. */
void ble_ll_done(ble_ll_t *ll, const ble_radio_result_t *result);
/* On the host's task after notify(), and before every ble_poll(). */
void ble_ll_poll(ble_ll_t *ll);

/* Channel selection (4.5.8). A map is five octets, channel 0 first. */
unsigned ble_channel_count(const uint8_t map[5]);
/* Algorithm 1 for an unmapped channel. */
uint8_t ble_channel_1(uint8_t unmapped, const uint8_t map[5]);
/* Algorithm 2 for an event of the link with this access address. */
uint8_t ble_channel_2(uint32_t access, uint16_t counter, const uint8_t map[5]);

/* AES-CCM of one data PDU (Vol 6 Part E): the first header octet, the
 * payload and a 4-octet MIC. For a driver whose core cannot do it, and
 * for the tests. `counter` is the direction's packet counter. */
void ble_ccm_seal(const uint8_t key[16], const uint8_t iv[8], uint64_t counter, bool from_central,
                  uint8_t header, uint8_t *data, unsigned size, uint8_t mic[4]);
bool ble_ccm_open(const uint8_t key[16], const uint8_t iv[8], uint64_t counter, bool from_central,
                  uint8_t header, uint8_t *data, unsigned size, const uint8_t mic[4]);
