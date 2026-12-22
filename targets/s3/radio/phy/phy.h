/* ESP32-S3 PHY bring-up for receiving, written for SumiOS.
 *
 * It powers the Wi-Fi domain, writes the static PHY state, tunes the
 * RF PLL with its own band search and calibrates the receive path.
 * It never transmits: no step powers the TX chain, starts a test tone,
 * enables the RF loopback or touches the TX power path.
 *
 * Fixed register values were measured on a Cardputer ADV and are in
 * measured.c with the run they came from. Facts, sources and evidence
 * levels are in ../notes/phy.md, section "Our PHY code". */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    PHY_SPIN = 100000,    /* polls before a hardware handshake times out */
    PHY_CHANNELS = 13,
    PHY_MHZ_LOW = 2402,     /* Bluetooth's band, and 2 MHz more: */
    PHY_MHZ_HIGH = 2482,    /* it receives channel 39, 2480 MHz, from there */
    PHY_HOP_LOW = 2400,     /* the frequencies the hop module's memory has */
    PHY_HOP_HIGH = 2484,
    PHY_GAINS = 83,         /* steps of the receive gain ladder, 1 dB each */
    PHY_FE_GAINS = 12,      /* room for distinct front-end gains */
    PHY_BB_GAINS = 6,       /* room for distinct baseband stage sets */
};

typedef enum {
    PHY_OK,
    PHY_TIMEOUT,      /* a hardware handshake never finished */
    PHY_NO_LOCK,      /* the RF PLL found no lock window, or lost it */
    PHY_BAD_CHANNEL,  /* channel outside 1..13 */
    PHY_UNMEASURED,   /* tuned, but a per-channel value is not yet measured */
    PHY_NO_HOP,       /* the hop module did not reach the channel */
    PHY_CAL_FAILED,   /* a receive calibration loop found no answer */
    PHY_TX_NOT_OFF,   /* a TX line, the TX hold or an ACK filter is not off */
    PHY_TX_REFUSED,   /* the transmit set-up or its evidence is missing */
} phy_status_t;

/* Register access. NULL in phy_config_t means direct 32-bit loads and
 * stores and a busy delay; tests pass a register model. */
typedef struct {
    uint32_t (*read)(void *context, uint32_t address);
    void (*write)(void *context, uint32_t address, uint32_t value);
    void (*delay_us)(void *context, unsigned us);
} phy_io_t;

/* DC codes (I, Q) for one front-end gain or one set of baseband stages. */
typedef struct {
    uint8_t key;
    uint16_t code[2];
} phy_dc_t;

typedef struct {
    const phy_io_t *io;
    void *context;
} phy_config_t;

typedef struct {
    phy_config_t config;
    unsigned channel;              /* 0 before the first tune, after a failed one and after phy_tune_mhz */
    /* VCO cap code per channel; 0 is the last frequency outside the channels:
     * the calibration's, then that of phy_tune_mhz or phy_hop_fill. */
    uint16_t cap[PHY_CHANNELS + 1];
    uint16_t cap_low[PHY_CHANNELS + 1], cap_high[PHY_CHANNELS + 1];
    uint8_t pll_current;           /* the PLL's own choice, held from its first search on */
    bool pll_fixed;
    unsigned pll_retries;          /* searches repeated since phy_start; 0 is normal */
    unsigned hop_repeats;          /* hop starts repeated because the PLL did not stand */
    unsigned restarts;             /* 1: phy_start had to begin again from no power */
    int16_t temperature_x10;       /* degrees C times 10, last reading */
    uint8_t tsens_raw;             /* 0: the last reading failed, or none yet */
    bool sensor_set;               /* the temperature sensor has our range */
    uint8_t fe_count, bb_count;
    phy_dc_t dc_fe[PHY_FE_GAINS], dc_bb[PHY_BB_GAINS];
    bool started;
    void *tx;                      /* transmit side; cleared by a start or a tune */
} phy_t;

/* Power the Wi-Fi domain, write the static state and the receive
 * calibration, then tune to `channel`. The CPU must run from the PLL with
 * an 80 MHz APB clock. It does not matter what used the modem before. A start
 * that fails is repeated once with the modem's power off for 5 ms between. */
phy_status_t phy_start(phy_t *phy, const phy_config_t *config, unsigned channel);

/* Retune to channel 1..13. Call with the MAC asleep. */
phy_status_t phy_tune(phy_t *phy, unsigned channel);

/* Tune to 2402..2482 MHz for the Bluetooth receiver, which works 2 MHz above
 * its channel: the caller adds them. Call after phy_start succeeded, with
 * the Wi-Fi MAC asleep and no Bluetooth event running.
 * Software then chooses the channel, not the Bluetooth core, until the next
 * phy_tune. No AGC, baseband or Bluetooth register changes. A failure after
 * the range check leaves the PLL unusable until the next good tune. */
phy_status_t phy_tune_mhz(phy_t *phy, unsigned mhz);

/* Search the PLL's cap for first, first + step, ... up to last, 2400 to 2484
 * MHz, and store each in the hop module's memory. Then the Bluetooth core
 * chooses the frequency of each event, until the next phy_tune_mhz. Under
 * 1 ms per frequency. Call as phy_tune_mhz, after every phy_start: the caps
 * are right only for the current that start has found. After a failure
 * software keeps the choice. phy_tune goes back to Wi-Fi. */
phy_status_t phy_hop_fill(phy_t *phy, unsigned first, unsigned last, unsigned step);

/* Pulse the MAC's reset with the baseband off, hold the transmitter off and
 * close the address filters, then restore the baseband enable. For the
 * reset hook of the MAC driver. On an error the baseband stays off. */
phy_status_t phy_mac_reset(phy_t *phy);

/* Read the on-chip temperature sensor, and set it up first if that was not
 * done with this phy_t. Needs phy->config only, no phy_start(); the rest of a
 * new phy_t must be zero. phy_stop() powers the sensor down. The chip's own
 * offset, if its eFuse has one, is taken off temperature_x10, not tsens_raw. */
phy_status_t phy_temperature(phy_t *phy);

/* Power the RF part down again. */
void phy_stop(phy_t *phy);

/* RF PLL divider for a centre frequency in MHz with the 40 MHz crystal:
 * 8.16 fixed point, integer part in bits 23:16. */
uint32_t phy_divider(unsigned mhz);

const char *phy_status_name(phy_status_t status);
