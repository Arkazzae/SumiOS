/* Bluetooth's radio on the board: the PHY, calibrated in slices, then the
 * driver peripheral.c on it with its interrupt. The way of the Wi-Fi's
 * wifi/radio.c, which cannot be shared as each has its own core to bring up.
 *
 * All of it lies in memory that somebody lends, s3_ble_memory_t: on the chip
 * ram_ble of the RAM plan. The caller owns the PHY (radio/owner.h) from
 * before start() until stop() has returned. For the scheduler's stack. */
#pragma once
#include "peripheral.h"
#if S3_BLE_TX
#include "../fiber.h"
#include "../radio/phy/phy.h"
#include "host.h"
#include "interrupt.h"
#include "txpath.h"

enum {
    S3_BLE_SLICE_US = 2000,     /* start() gives the turn back after this */
    S3_BLE_STACK = 4096,        /* of the calibration, then of the interrupt */
    S3_BLE_WARM = 30000,        /* ms between two looks at the temperature */
};

typedef enum {
    S3_BLE_OK,
    S3_BLE_NO_DATA,     /* the transmit side is not measured: txdata.c */
    S3_BLE_BAD_CLOCK,   /* the CPU does not run from the PLL */
    S3_BLE_PHY,         /* see `phy` */
    S3_BLE_NOT_QUIET,   /* the Wi-Fi MAC would not stop to receive */
    S3_BLE_CORE,        /* see `core` */
    S3_BLE_STACK_LOST,
    S3_BLE_PATH,        /* the transmitter could not be set up or held */
} s3_ble_error_t;

typedef struct {
    uint8_t error;              /* s3_ble_error_t, of the last start */
    uint8_t phy;                /* phy_status_t */
    int8_t core;                /* ble_core_status_t */
    uint16_t slices, peak;      /* turns and bytes of stack of that start */
    uint32_t longest;           /* us in the longest slice */
} s3_ble_facts_t;

/* NULL for a hook means the chip itself. */
typedef struct {
    void *context;
    uint32_t (*read)(void *context, uint32_t address);
    void (*write)(void *context, uint32_t address, uint32_t value);
    uint32_t (*cycles)(void *context);
    uint32_t (*address)(void *context, const volatile void *pointer);
    const ble_tx_data_t *data;  /* NULL: ble_tx_data */
} s3_ble_port_t;

typedef struct {
    s3_ble_kept_t kept;         /* first: interrupt.h */
    uint8_t stack[S3_BLE_STACK] __attribute__((aligned(16)));
    ble_peripheral_memory_t core;
    ble_peripheral_t driver;
    phy_t phy;
    ble_tx_t tx;
    s3_fiber_t fiber;
    ble_ll_t ll;
    ble_host_t host;
    uint32_t warmed;            /* the last look at the temperature */
    /* system.c's. */
    ble_controller_t controller;
    ble_radio_t radio;
    uint32_t again, due, until; /* next look for the radio, next poll, end of a linger or a goodbye */
    uint8_t breaks;
    bool lingers, unsaved;
} s3_ble_memory_t;

/* The hooks. Touches no register. */
void s3_ble_radio_init(const s3_ble_port_t *port);
/* 0: call again on the next turn. 1: it runs, and *radio is what ble_ll_init()
 * takes; interrupts come from the first event on. -1: it failed and is off. The
 * link layer m->ll must be fit for ble_ll_done() before the first event. */
int s3_ble_radio_start(s3_ble_memory_t *m, ble_radio_t *radio, uint32_t now);
/* Silence at once, from any state. */
void s3_ble_radio_stop(void);
/* Once after each notify() of the driver: the link layer has work. */
bool s3_ble_radio_told(void);
/* On a turn of the task while it runs: is the power still vouched for? The answer
 * is in s3_ble_radio_broken(). */
void s3_ble_radio_warm(uint32_t now);
/* The core did not come back from a reset, or the transmitter had to be held.
 * Stop it. */
bool s3_ble_radio_broken(void);
const s3_ble_facts_t *s3_ble_radio_facts(void);
#endif
