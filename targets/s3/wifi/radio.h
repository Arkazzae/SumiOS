/* The Wi-Fi radio of the ESP32-S3 for manager.h: our PHY (../radio/phy),
 * the receive driver (mac.c) and what holds them together.
 *
 * It only listens. Without -DS3_WIFI_TX=1 send() refuses every frame,
 * mac_tx.c is not used, the hardware acknowledges nothing and the PHY holds
 * the transmitter off. With the switch it needs the two of
 * ../radio/wifi_power.h as well, and has run against a model only.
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
#endif

#ifndef S3_WIFI_BUFFERS
#define S3_WIFI_BUFFERS 16 /* receive buffers, 1,616 bytes each */
#endif

enum {
    S3_RADIO_SLICE_US = 2000, /* start() gives the turn back after this */
    S3_RADIO_STACK = 4096,    /* for the calibration */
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
    /* mac_tx.h. Without a run nothing is sent. The hooks in `tx` get the
     * s3_radio_t, so wifi_radio_power fits. */
    const wifi_tx_config_t *tx;
    const wifi_tx_run_t *run;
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
    s3_radio_facts_t facts;
} s3_radio_t;

/* Fill the manager's interface. Touches no register. */
void s3_radio_init(s3_radio_t *r, const s3_radio_port_t *port, s3_wifi_radio_t *radio);
/* Counters of the receive ring, or NULL while the radio is off. */
const wifi_mac_stats_t *s3_radio_stats(const s3_radio_t *r);
