/* A passive scan over the advertising channels: core.h plus what the
 * front end needs around it. It owns the baseband, the core's radio timing
 * and the coexistence, and steps from channel to channel. Like core.c it
 * transmits nothing.
 *
 * Before start() the receive PHY must be powered and calibrated, the Wi-Fi
 * MAC must not run, and phy_hop_fill() must have stored 2404, 2428 and
 * 2482 MHz: the core receives 2 MHz above each channel and tunes itself.
 * start() refuses with BLE_CORE_NO_RADIO while software owns the channel, as
 * after phy_tune_mhz(), phy_stop() or a failed fill. That proves who owns
 * the channel, not that the three entries are there: phy_tune(), and so
 * phy_start(), hands it over with only its own Wi-Fi channel stored. A scan
 * without the entries is deaf.
 * Evidence is in ../radio/notes/ble.md, section
 * "What a passive scan needs". */
#pragma once
#include "core.h"

enum {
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
/* Hand on what has arrived. When the time on a channel is over, go on
 * with the next one. Call it at least every 2 ms. */
ble_core_status_t ble_scan_poll(ble_scan_t *s);
void ble_scan_stop(ble_scan_t *s);
