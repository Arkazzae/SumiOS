/* The driver behind radio.h: advertising events and the peripheral's side
 * of a connection on the ESP32-S3's Bluetooth LE core.
 *
 * It exists only with S3_BLE_TX, which a product gets from on.h. Without it this header
 * declares nothing and peripheral.c is empty. With it, nothing is sent
 * unless the PHY vouches for the output power: start() asks for all 40
 * channels, and every event asks again for its own.
 *
 * It has run against a model only, never on a board. Register facts and
 * their evidence are in ../radio/notes/ble.md, section "Peripheral driver". */
#pragma once
#include "on.h"
#ifndef S3_BLE_TX
#define S3_BLE_TX 0
#endif
#if S3_BLE_TX
#include "ll.h"
#include "scan.h"

enum {
    BLE_PERIPHERAL_BUFFERS = 8,   /* received packets, empty ones too */
    BLE_PERIPHERAL_SENDS = BLE_RADIO_TX + 1,
    /* How long the receiver may be deaf after the core has tuned. Run 9 bounds
     * it by its bins of 0.1 ms. The driver opens each window this much
     * earlier. From T_IFS, 150 us, on no answer would be heard. */
    BLE_PERIPHERAL_DEAF_US = 100,
    BLE_PERIPHERAL_NO_POWER = -1000, /* the PHY does not vouch */
    BLE_PERIPHERAL_CEILING = 32,     /* quarter dBm EIRP: 8 dBm */
};

/* What the core reads and writes in RAM, 3,404 bytes. The rules of
 * ble_core_memory_t apply. */
typedef struct {
    _Alignas(4) volatile uint16_t table[0x148 / 2];
    _Alignas(4) volatile uint16_t control[92 / 2];
    _Alignas(4) volatile uint16_t ring[BLE_PERIPHERAL_BUFFERS][10];
    _Alignas(4) volatile uint16_t send[BLE_PERIPHERAL_SENDS][7];
    _Alignas(4) volatile uint8_t payload[BLE_PERIPHERAL_SENDS][40];
    _Alignas(4) volatile uint8_t buffer[BLE_PERIPHERAL_BUFFERS][0x110];
} ble_peripheral_memory_t;

typedef struct {
    void *context;              /* passed to every hook */
    ble_ll_t *ll;               /* gets ble_ll_done() */
    const ble_scan_io_t *io;    /* as in scan.h */
    uint32_t (*address)(void *context, const volatile void *pointer);
    /* Hold back the interrupt that calls ble_peripheral_interrupt(), and
     * let it go again. They nest. */
    uint32_t (*hold)(void *context);
    void (*restore)(void *context, uint32_t held);
    void (*notify)(void *context);  /* ble_radio_t's */
    void (*spin)(void *context);    /* on every poll of a wait, may be NULL */
    /* The PHY, called by start() in this order. fill() stores the
     * frequencies of all channels, 2402 to 2482 MHz in steps of 2, and that
     * ends any statement of power. vouch() makes a new one and lifts the
     * hold on the transmitter. power() is the output in quarter dBm at a
     * frequency and gain, or BLE_PERIPHERAL_NO_POWER. silence() holds the
     * transmitter off, whatever came before. */
    bool (*fill)(void *context);
    bool (*vouch)(void *context);
    int (*power)(void *context, unsigned mhz, unsigned gain);
    void (*silence)(void *context);
    /* The transmit half of the core's timing words. The repository has no
     * values, and start() refuses without any. */
    const ble_core_field_t *timing;
    unsigned timing_count;
    uint8_t gain;               /* TXPWR, the PHY's to define */
    uint16_t ppm;               /* the clock's worst error */
    uint16_t latency;           /* us the interrupt may be held off, at most 5000 */
} ble_peripheral_config_t;

typedef struct {
    uint32_t events, missed;    /* ran; could not run */
    uint32_t refused;           /* of the missed: no power, or not as set up */
    uint32_t stalled;           /* never ended: the core was reset */
    uint32_t overrun;           /* the core wrote past the end of a buffer */
    uint32_t error;             /* last value of the core's error register */
} ble_peripheral_stats_t;

/* Use only the functions below. broken and stats may be read. */
typedef struct {
    ble_peripheral_config_t config;
    ble_peripheral_memory_t *memory;
    uint32_t arbiter, held;
    volatile uint8_t state;
    bool on;
    volatile bool broken;       /* the core did not come back: call stop() */
    bool blind;                 /* no buffer free and nothing to send: see describe() */
    bool quietly;               /* cancelled while running: no ble_ll_done() */
    uint64_t slots;             /* half slots, the core's 28 bits extended */
    uint32_t clock;             /* the core's own at that time */
    uint32_t up;                /* half us within the half slot */
    uint32_t opening[2];        /* half slot and half us */
    uint8_t entry, programmed;
    uint8_t head, pending;      /* ring: oldest buffer in use, buffers looked at */
    uint8_t keep[BLE_PERIPHERAL_BUFFERS]; /* payload to hand over, 0 none */
    uint8_t sn, nesn;           /* followed from the packets received */
    const ble_radio_event_t *event;
    ble_radio_result_t result;
    ble_peripheral_stats_t stats;
} ble_peripheral_t;

/* Take the front end, set the core up and fill in the radio for ble_ll_init().
 * The PHY must be calibrated for reception and the Wi-Fi MAC must not
 * run. BLE_CORE_NO_RADIO: the PHY failed, does not vouch, or software owns
 * the channel. After any failure the transmitter is held off and the core is
 * in reset. */
ble_core_status_t ble_peripheral_start(ble_peripheral_t *p, const ble_peripheral_config_t *config,
                                       ble_peripheral_memory_t *memory, ble_radio_t *radio);
/* From the core's interrupt, source 8. */
void ble_peripheral_interrupt(ble_peripheral_t *p);
/* Silence at once, from the task and also in the middle of an event. No
 * ble_ll_done() follows, so ble_ll_init() must run before the next start(). A
 * friendly end is the host's: ble_off(), then wait for the link to close.
 * Clears the session key from the core's memory. */
void ble_peripheral_stop(ble_peripheral_t *p);
#endif
