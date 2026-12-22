/* Receive side of the ESP32-S3 Bluetooth LE core. It listens to one
 * advertising channel at a time and hands on what it hears. It never
 * transmits: the only event it can program is a passive scan, no
 * transmit descriptor exists, and the part of the exchange memory that
 * would hold one is not mapped. It implements no ble_radio_t; that
 * driver comes after this one has worked on a device.
 *
 * The PHY must be powered and calibrated and the Bluetooth clocks must
 * run. Register facts and their sources are in ../radio/notes/ble.md,
 * the order of the steps in its section "Passive receiver". */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    BLE_CORE_BASE = 0x60031000u,
    BLE_CORE_VERSION = 0x09001b00u,
    BLE_CORE_BUFFERS = 8,        /* received PDUs until poll takes them */
    BLE_CORE_SLOTS = 0x3fff,     /* longest event, in slots of 625 us */
    BLE_CORE_SPIN = 100000,      /* polls before a wait times out */
};

/* What the core reads and writes in RAM, 2,756 bytes. The core sees it
 * as "exchange memory" through a mapping unit, one segment per member.
 * It must lie in 0x3fc00000 to 0x3fcfffff. The CPU touches it in 16-bit
 * units. */
typedef struct {
    _Alignas(4) volatile uint16_t table[0x148 / 2]; /* 16 events, frequencies */
    _Alignas(4) volatile uint16_t control[92 / 2];  /* one control structure */
    _Alignas(4) volatile uint16_t ring[BLE_CORE_BUFFERS][10];
    _Alignas(4) volatile uint8_t buffer[BLE_CORE_BUFFERS][0x110];
} ble_core_memory_t;

/* Register access for tests. NULL in ble_core_config_t means direct
 * 32-bit loads and stores. `offset` is from BLE_CORE_BASE. */
typedef struct {
    uint32_t (*read)(void *context, unsigned offset);
    void (*write)(void *context, unsigned offset, uint32_t value);
} ble_core_io_t;

/* A field of one of the core's radio registers: power-up times, path
 * delays, prefetch. They are values of the board and must be measured
 * on it. start() refuses any other register. */
typedef struct {
    uint16_t offset;
    uint32_t mask, value;
} ble_core_field_t;

/* One advertising PDU with a good CRC. */
typedef struct {
    uint8_t channel;    /* 37 to 39, as the core reports it */
    uint8_t type;       /* PDU type, bits 3:0 of the header */
    bool tx_random, rx_random; /* TxAdd, RxAdd */
    int8_t rssi;        /* dBm */
    uint8_t size;
    const uint8_t *payload; /* valid during the call */
} ble_core_rx_t;

typedef struct {
    void *context;             /* passed to every hook except receive */
    void *sink;                /* passed to receive */
    const ble_core_io_t *io;
    /* Device address of a RAM pointer. NULL: the pointer itself. */
    uint32_t (*address)(void *context, const volatile void *pointer);
    /* Set the receive baseband for Bluetooth. Called once by start(). */
    bool (*baseband)(void *context);
    /* Tune the receiver to the channel at `mhz`: 2402, 2426 or 2480. The
     * PLL must then stand higher, see BLE_SCAN_OFFSET_MHZ in scan.h.
     * Called by listen(). */
    bool (*tune)(void *context, unsigned mhz);
    void (*receive)(void *sink, const ble_core_rx_t *rx);
    void (*spin)(void *context); /* on every poll of a wait, may be NULL */
    const ble_core_field_t *radio;
    unsigned radio_count;
} ble_core_config_t;

typedef struct {
    uint32_t events;    /* ended on their own */
    uint32_t missed;    /* the core skipped the event: too late */
    uint32_t good;      /* delivered */
    uint32_t bad_crc;   /* only the CRC was wrong */
    uint32_t bad;       /* any other receive error */
    uint32_t overrun;   /* the core wrote past the end of a buffer */
    uint32_t error;     /* last value of the core's error register */
} ble_core_stats_t;

typedef enum {
    BLE_CORE_OK = 0,
    BLE_CORE_BAD_ARGS = -1,
    BLE_CORE_NO_RESET = -2,    /* the reset never finished */
    BLE_CORE_WRONG_CORE = -3,  /* the version register differs */
    BLE_CORE_NO_CLOCK = -4,    /* the half-slot clock stands still */
    BLE_CORE_NOT_MAPPED = -5,  /* a mapping register did not take */
    BLE_CORE_NO_RADIO = -6,    /* baseband() or tune() failed */
    BLE_CORE_BUSY = -7,        /* an event is running */
    BLE_CORE_LOUD = -8,        /* quiet() failed: nothing was started */
    BLE_CORE_SENT = -9,        /* the core reported a transmitted packet */
    BLE_CORE_FAULT = -10,      /* an error interrupt */
    BLE_CORE_STALLED = -11,    /* the event never ended */
    BLE_CORE_OFF = -12,        /* start() has not run, or the core is stopped */
} ble_core_status_t;

typedef struct {
    ble_core_config_t config;
    ble_core_memory_t *memory;
    bool on, running;
    uint8_t entry;      /* next of the 16 event entries */
    uint8_t head;       /* next buffer the core fills */
    uint8_t programmed; /* entry of the running event */
    uint32_t deadline;  /* half slots, when a running event has stalled */
    ble_core_stats_t stats;
} ble_core_t;

/* Reset the core and set it up to receive. Starts no event. */
ble_core_status_t ble_core_start(ble_core_t *c, const ble_core_config_t *config,
                                 ble_core_memory_t *memory);
/* Listen once on channel 37, 38 or 39 for 1 to BLE_CORE_SLOTS slots. */
ble_core_status_t ble_core_listen(ble_core_t *c, unsigned channel, unsigned slots);
/* Hand on what has arrived. OK while the event runs and after it ended:
 * see running. Any other result means the core has been switched off.
 * Call it at least every 2 ms; the core drops PDUs when all buffers are
 * full. */
ble_core_status_t ble_core_poll(ble_core_t *c);
/* Switch the core off, also in the middle of an event. */
void ble_core_stop(ble_core_t *c);
/* True if nothing the core could be told to do would transmit. Reads the
 * registers and the exchange memory. listen() checks it before it starts
 * an event. */
bool ble_core_quiet(ble_core_t *c);
