/* The Wi-Fi radio of the ESP32-S3 for manager.h: our PHY (../radio/phy),
 * the receive driver (mac.c) and what holds them together.
 *
 * It only listens. Without -DS3_WIFI_TX=1 send() refuses every frame,
 * mac_tx.c is not used, the hardware acknowledges nothing and the PHY holds
 * the transmitter off. With the switch it needs the two of
 * ../radio/wifi_power.h as well, and has run against a model only. It still
 * sends nothing until all of this holds:
 * - the measured data (../radio/phy/txdata.c) let the PHY release its path.
 *   When they do not, the radio only listens;
 * - the PHY vouches for the power on this channel at the last temperature;
 * - a run is open. A lab build gives one. The product (WIFI_TX_PRODUCT) opens
 *   its own in s3_radio_turn, 10 s long and renewed every second, only from the
 *   scheduler and only while the watchdog runs.
 *
 * start() calibrates in slices of about 2 ms, one on each scheduler turn.
 * The PHY code runs on a fiber whose stack lies in the receive buffers,
 * which nobody uses yet. After stop() the MAC stays in reset.
 *
 * The PHY has one owner at a time. Do not start this while Bluetooth
 * listens. Evidence and measurements are in ../radio/notes/wifi-driver.md. */
#pragma once
#include "manager.h"
#include "mac.h"
#include "../radio/phy/phy.h"

#ifndef S3_WIFI_TX
#define S3_WIFI_TX 0
#endif
#if S3_WIFI_TX
#include "../radio/wifi_power.h"
#include "../radio/phy/txdata.h"
#endif

/* Receive buffers, 1,616 bytes each. What sending needs takes the place of
 * three. */
#ifndef S3_WIFI_BUFFERS
#if S3_WIFI_TX
#define S3_WIFI_BUFFERS 13
#else
#define S3_WIFI_BUFFERS 16
#endif
#endif

enum {
    S3_RADIO_SLICE_US = 2000, /* start() gives the turn back after this */
    S3_RADIO_STACK = 4096,    /* for the calibration */
#if S3_WIFI_TX
    S3_RADIO_RENEW = 1000,    /* ms after which a run is counted from zero */
    /* ms between two readings of the temperature. Twice that without a quiet
     * moment for one, and the last one no longer counts. */
    S3_RADIO_WARM = 60000,
    S3_RADIO_WARM_AGAIN = 10000, /* after one that failed, which polls for long */
#endif
};

/* What the driver takes from the system. Every hook gets `context`. NULL
 * for `read`, `write`, `cycles` or `address` means the chip itself. */
typedef struct {
    void *context;
    uint32_t (*read)(void *context, uint32_t address);
    void (*write)(void *context, uint32_t address, uint32_t value);
    /* The CPU's cycle counter. */
    uint32_t (*cycles)(void *context);
    /* Device address of a RAM pointer. */
    uint32_t (*address)(void *context, const void *pointer);
    /* Uptime. Required. */
    uint32_t (*milliseconds)(void *context);
    /* The system's own random source, vault_random. Without it a search
     * works and a join does not. */
    bool (*random)(void *context, uint8_t *out, unsigned size);
    uint8_t mac[6];
#if S3_WIFI_TX
    /* mac_tx.h. The hooks in `tx` get the s3_radio_t, so wifi_radio_power
     * fits. NULL is the product's: 1 Mbit/s, 6 for data, up to 7 attempts. */
    const wifi_tx_config_t *tx;
    /* For a lab build: opened once with the radio, never renewed. NULL sends
     * nothing. The product does not look at it. */
    const wifi_tx_run_t *run;
    /* Sequencer programs, gain and evidence. NULL refuses. */
    const phy_tx_data_t *data;
    /* Whether a watchdog would end a hang. NULL is no: no run opens. */
    bool (*guarded)(void *context);
#endif
} s3_radio_port_t;

typedef enum {
    S3_RADIO_OK,
    S3_RADIO_BAD_MEMORY, /* too little, or not aligned to 16 */
    S3_RADIO_BAD_CLOCK,  /* the CPU does not run from the PLL */
    S3_RADIO_PHY,        /* see `phy` */
    S3_RADIO_MAC,        /* see `mac` */
    S3_RADIO_NOT_QUIET,  /* receiving would not stop before the baseband ran */
    S3_RADIO_STACK_LOST, /* the calibration's stack was damaged */
} s3_radio_error_t;

/* About the last start and what followed. */
typedef struct {
    uint8_t error;              /* s3_radio_error_t */
    uint8_t phy;                /* phy_status_t */
    /* The PHY's own counters when the start ended, well or not. All are 0
     * after a clean start, and after one that was stopped on the way. */
    uint8_t restarts;           /* 1: it had to begin again from no power */
    uint16_t pll_retries;       /* searches of the RF PLL that were repeated */
    uint16_t hop_repeats;       /* hop starts that were repeated */
    int8_t mac;                 /* what wifi_mac_start said */
    uint16_t slices, peak;      /* turns used, bytes of stack used */
    uint32_t longest;           /* us in the longest slice */
    uint32_t tune;              /* us in the longest retune */
    uint32_t failed_tunes;
#if S3_WIFI_TX
    uint8_t path;               /* phy_status_t of the transmit set-up */
    uint8_t release;            /* and of the last release */
    uint32_t runs;              /* opened or renewed */
#endif
} s3_radio_facts_t;

typedef struct s3_radio_memory s3_radio_memory_t;
/* Stays for good. The rest lies in the memory lent to start(). */
typedef struct {
#if S3_WIFI_TX
    wifi_radio_t power;        /* first, for wifi_radio_power */
#endif
    s3_radio_port_t port;
    s3_radio_memory_t *lent; /* NULL while off */
    unsigned mhz;
    uint32_t turn;             /* cycle count when the slice began */
    uint32_t polled;           /* the address of a poll loop, and its length */
    unsigned polls;
    bool powered, listening, refused;
#if S3_WIFI_TX
    uint32_t warmed;           /* ms, when the temperature was read */
#endif
    s3_radio_facts_t facts;
} s3_radio_t;

/* Fill the manager's interface. Touches no register. */
void s3_radio_init(s3_radio_t *r, const s3_radio_port_t *port, s3_wifi_radio_t *radio);
#if S3_WIFI_TX
/* Once on each turn of the scheduler, never from a fiber: read the temperature
 * when it is due, and renew the run while the watchdog runs and the power is
 * vouched for. False when the radio cannot go on: the hardware kept a frame, or
 * the PHY had to cut the power. Then stop() it. */
bool s3_radio_turn(s3_radio_t *r);
/* The PHY has cut the power of the Wi-Fi domain. Until the next start nothing
 * may touch the PHY or the MAC. */
bool s3_radio_is_cut(const s3_radio_t *r);
#endif
/* Counters of the receive ring, or NULL while the radio is off. */
const wifi_mac_stats_t *s3_radio_stats(const s3_radio_t *r);
