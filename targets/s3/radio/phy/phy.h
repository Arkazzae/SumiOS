/* ESP32-S3 PHY bring-up for receiving, written for SumiOS.
 *
 * It powers the Wi-Fi domain, writes the static PHY state, tunes the
 * RF PLL with its own band search and loads the receive calibration.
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
};

typedef enum {
    PHY_OK,
    PHY_TIMEOUT,      /* a hardware handshake never finished */
    PHY_NO_LOCK,      /* the RF PLL found no lock window */
    PHY_BAD_CHANNEL,  /* channel outside 1..13 */
    PHY_UNMEASURED,   /* tuned, but a per-channel value is not yet measured */
    PHY_NOT_CALIBRATED, /* static state written, receive calibration missing */
    PHY_NO_HOP,       /* the hop module did not reach the channel */
} phy_status_t;

/* Register access. NULL in phy_config_t means direct 32-bit loads and
 * stores and a busy delay; tests pass a register model. */
typedef struct {
    uint32_t (*read)(void *context, uint32_t address);
    void (*write)(void *context, uint32_t address, uint32_t value);
    void (*delay_us)(void *context, unsigned us);
} phy_io_t;

/* One entry of the receive gain memory (FE gain port). */
typedef struct {
    uint8_t index;
    uint32_t low, high;
} phy_gain_t;

/* Receive calibration results that this code does not compute yet: the
 * RX DC codes in the gain memory, the RX IQ correction, eight RF-top
 * trims and the 32 front-end bytes at FE 0x014-0x030, all of which move
 * between runs. A lab build passes values captured on
 * one board. Product builds pass NULL until the closed-loop steps for
 * them exist (notes, "Steps still open"). */
typedef struct {
    const phy_gain_t *gain;        /* applied once at start */
    unsigned gain_count;
    const phy_gain_t *channel_gain[PHY_CHANNELS + 1]; /* per channel, may be NULL */
    unsigned channel_gain_count[PHY_CHANNELS + 1];
    uint32_t iq;                   /* FE IQ correction word */
    uint8_t top_trim[8];           /* RF top 0x14-0x17, 0x1c-0x1f */
    uint32_t rx_comp[8];           /* FE 0x014-0x030 */
} phy_rx_cal_t;

typedef struct {
    const phy_io_t *io;
    void *context;
    const phy_rx_cal_t *rx_cal;    /* may be NULL */
} phy_config_t;

typedef struct {
    phy_config_t config;
    unsigned channel;              /* 0 until the first tune */
    uint8_t cap[PHY_CHANNELS + 1]; /* VCO cap code chosen per channel */
    uint8_t cap_low[PHY_CHANNELS + 1], cap_high[PHY_CHANNELS + 1];
    int16_t temperature_x10;       /* degrees C times 10, last reading */
    uint8_t tsens_raw;
    bool started;
} phy_t;

/* Power the Wi-Fi domain, write the static state and the receive
 * calibration, then tune to `channel`. The CPU must run from the PLL with
 * an 80 MHz APB clock. Returns PHY_NOT_CALIBRATED when rx_cal is NULL:
 * everything else is done, but reception is not expected to work. */
phy_status_t phy_start(phy_t *phy, const phy_config_t *config, unsigned channel);

/* Retune to channel 1..13. Call with the MAC asleep. */
phy_status_t phy_tune(phy_t *phy, unsigned channel);

/* Read the on-chip temperature sensor. */
phy_status_t phy_temperature(phy_t *phy);

/* Power the RF part down again. */
void phy_stop(phy_t *phy);

/* RF PLL divider for a centre frequency in MHz with the 40 MHz crystal:
 * 8.16 fixed point, integer part in bits 23:16. */
uint32_t phy_divider(unsigned mhz);

const char *phy_status_name(phy_status_t status);
