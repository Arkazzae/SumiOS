/* A passive scan over the advertising channels: core.h plus what the
 * front end needs around it. It owns the receive offset, the baseband, the
 * core's radio timing and the coexistence, and steps from channel to
 * channel.
 * Like core.c it transmits nothing.
 *
 * Before start() the receive PHY must be powered and calibrated and the
 * Wi-Fi MAC must not run. Evidence is in ../radio/notes/ble.md, section
 * "What a passive scan needs". */
#pragma once
#include "core.h"

enum {
    /* The PLL stands this far above the channel. Measured for reception on
     * all three channels. It says nothing about transmitting. */
    BLE_SCAN_OFFSET_MHZ = 2,
    BLE_SCAN_37 = 1, BLE_SCAN_38 = 2, BLE_SCAN_39 = 4, BLE_SCAN_ALL = 7,
};

/* Register access for tests, with full addresses. NULL: direct. */
typedef struct {
    uint32_t (*read)(void *context, uint32_t address);
    void (*write)(void *context, uint32_t address, uint32_t value);
} ble_scan_io_t;

typedef struct {
    void *context;             /* passed to every hook except receive */
    void *sink;                /* passed to receive */
    const ble_scan_io_t *io;
    uint32_t (*address)(void *context, const volatile void *pointer); /* as in core.h */
    /* Tune the PLL to `mhz`: 2404, 2428 or 2482, the offset included.
     * phy_tune_mhz does it, with software choosing the channel. */
    bool (*tune)(void *context, unsigned mhz);
    void (*receive)(void *sink, const ble_core_rx_t *rx);
    void (*spin)(void *context); /* as in core.h, may be NULL */
    unsigned channels;         /* BLE_SCAN_ bits */
    unsigned slots;            /* on each channel, 1 to BLE_CORE_SLOTS */
} ble_scan_config_t;

typedef struct {
    ble_scan_config_t config;
    ble_core_t core;           /* core.stats counts over all channels */
    uint32_t arbiter;          /* its word, as found */
    uint8_t channel;           /* listening now */
    bool on;
} ble_scan_t;

/* Take the front end and listen on the first channel. After a result
 * other than BLE_CORE_OK, here or from poll, the scan is off and the
 * arbiter is as it was found. */
ble_core_status_t ble_scan_start(ble_scan_t *s, const ble_scan_config_t *config,
                                 ble_core_memory_t *memory);
/* Hand on what has arrived. When the time on a channel is over, tune to
 * the next one. Call it at least every 2 ms. */
ble_core_status_t ble_scan_poll(ble_scan_t *s);
void ble_scan_stop(ble_scan_t *s);
