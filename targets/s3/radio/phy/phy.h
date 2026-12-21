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
    PHY_GAIN_ENTRIES = 256, /* indices of the gain memory */
    PHY_FE_GAINS = 12,      /* distinct front-end gains in a ladder */
    PHY_BB_GAINS = 6,       /* distinct baseband stage sets in a ladder */
};

typedef enum {
    PHY_OK,
    PHY_TIMEOUT,      /* a hardware handshake never finished */
    PHY_NO_LOCK,      /* the RF PLL found no lock window */
    PHY_BAD_CHANNEL,  /* channel outside 1..13 */
    PHY_UNMEASURED,   /* tuned, but a per-channel value is not yet measured */
    PHY_NOT_CALIBRATED, /* static state written, receive calibration missing */
    PHY_NO_HOP,       /* the hop module did not reach the channel */
    PHY_CAL_FAILED,   /* a receive calibration loop found no answer */
    PHY_TX_NOT_OFF,   /* a TX line was not zero: calibration refused */
} phy_status_t;

/* Register access. NULL in phy_config_t means direct 32-bit loads and
 * stores and a busy delay; tests pass a register model. */
typedef struct {
    uint32_t (*read)(void *context, uint32_t address);
    void (*write)(void *context, uint32_t address, uint32_t value);
    void (*delay_us)(void *context, unsigned us);
} phy_io_t;

/* What the receive calibration needs to know and cannot measure. The
 * repository holds no such data yet: a lab build passes its own, product
 * builds pass NULL (notes, "Receive calibration"). */
typedef struct {
    /* Gain code per gain memory index from 0: bits 14:8 front-end gain,
     * bits 7:3 baseband stages, bits 2:0 fine step. */
    const uint16_t *gain;
    unsigned gain_count;           /* up to PHY_GAIN_ENTRIES */
    /* RF-top trims 0x14-0x17, 0x1c-0x1f from the measured RC code:
     * trim = ((code + rc_offset) * ratio >> 12) - trim_offset. */
    uint8_t rc_offset, trim_offset;
    uint16_t trim_ratio[8];
} phy_rx_cal_t;

/* DC codes (I, Q) for one front-end gain or one set of baseband stages. */
typedef struct {
    uint8_t key;
    uint16_t code[2];
} phy_dc_t;

typedef struct {
    const phy_io_t *io;
    void *context;
    const phy_rx_cal_t *rx_cal;    /* may be NULL */
} phy_config_t;

typedef struct {
    phy_config_t config;
    unsigned channel;              /* 0 until the first tune */
    uint8_t cap[PHY_CHANNELS + 1]; /* VCO cap code per channel; 0 is calibration */
    uint8_t cap_low[PHY_CHANNELS + 1], cap_high[PHY_CHANNELS + 1];
    int16_t temperature_x10;       /* degrees C times 10, last reading */
    uint8_t tsens_raw;
    uint8_t rc_code;               /* filter RC code, last measurement */
    uint8_t fe_count, bb_count;
    phy_dc_t dc_fe[PHY_FE_GAINS], dc_bb[PHY_BB_GAINS];
    /* Highest front-end gain, per channel: what DAC 2 needs on top of
     * dc_bb for each stage set. Valid when the channel's bit is set. */
    uint16_t top_done;
    int8_t top[PHY_CHANNELS + 1][PHY_BB_GAINS][2];
    bool started, calibrated;
} phy_t;

/* Power the Wi-Fi domain, write the static state and the receive
 * calibration, then tune to `channel`. The CPU must run from the PLL with
 * an 80 MHz APB clock. Returns PHY_NOT_CALIBRATED when rx_cal is NULL:
 * everything else is done, but reception is not expected to work. */
phy_status_t phy_start(phy_t *phy, const phy_config_t *config, unsigned channel);

/* Retune to channel 1..13. Call with the MAC asleep. The first tune to a
 * channel also measures its DC codes for the highest gain. */
phy_status_t phy_tune(phy_t *phy, unsigned channel);

/* Read the on-chip temperature sensor. */
phy_status_t phy_temperature(phy_t *phy);

/* Power the RF part down again. */
void phy_stop(phy_t *phy);

/* RF PLL divider for a centre frequency in MHz with the 40 MHz crystal:
 * 8.16 fixed point, integer part in bits 23:16. */
uint32_t phy_divider(unsigned mhz);

const char *phy_status_name(phy_status_t status);
