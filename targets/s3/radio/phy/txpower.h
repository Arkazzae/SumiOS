/* Transmit side of the PHY: one low gain, a hard off, and the statement
 * of output power that the MAC driver asks for.
 *
 * It exists only in a build with -DPHY_TRANSMIT=1. Without it this header
 * declares nothing and txpower.c is empty.
 *
 * With it, phy_tx_open() prepares the path and leaves the transmitter held
 * off. phy_tx_release() lifts the hold, and only when measured evidence
 * vouches for the power. There is no test tone and no TX calibration here.
 *
 * The code has run against a model only. Facts, sources and evidence
 * levels are in ../notes/phy.md, "Transmit path". */
#pragma once
#ifndef PHY_TRANSMIT
#define PHY_TRANSMIT 0
#endif
#if PHY_TRANSMIT
/* The one PA gain code this build may use. Codes are two fields and not in
 * order of power, so a build names one instead of a maximum. The product's is
 * the default here and belongs to the data in txdata.c. */
#ifndef PHY_TX_PA
#define PHY_TX_PA 0
#endif
#include "phy.h"

enum {
    PHY_TX_NO_POWER = -1000,   /* the MAC driver's value for "not vouched for" */
    PHY_TX_CEILING = 32,       /* quarter dBm EIRP: 8 dBm */
    PHY_TX_FLOOR = -200,       /* quarter dBm: a lower reading saw no transmission */
    /* The bound counts as measured up to so far from the evidence, in 0.1
     * degrees C. Beyond, it grows by PHY_TX_SLOPE quarter dB for every
     * PHY_TX_SLOPE_STEP begun, colder or warmer. The slope is an assumption
     * that a device has to check. */
    PHY_TX_DRIFT = 150,
    PHY_TX_SLOPE = 4,
    PHY_TX_SLOPE_STEP = 100,
    /* What another board of the same model may send above the one that was
     * measured, in quarter dB. 6 dB is our assumption: nobody has measured it. */
    PHY_TX_SPREAD = 24,
    PHY_TX_ON_WORDS = 8,
    PHY_TX_OFF_WORDS = 3,
    PHY_TX_PA_ON_WORDS = 3,
    PHY_TX_PA_OFF_WORDS = 2,
    /* Least margin in quarter dB for each kind of evidence. */
    PHY_TX_DETECTOR_MARGIN = 24,
    PHY_TX_RECEIVER_MARGIN = 60,
    PHY_TX_SUBSTITUTION_MARGIN = 24,
    /* Least effort for evidence by substitution. */
    PHY_TX_FRAMES = 60,
    PHY_TX_POSITIONS = 3,
    PHY_TX_REFERENCES = 2,
};

/* What the path needs and cannot find out itself. The repository holds no
 * such data yet: a lab build passes its own, the product that of txdata.c. */
typedef struct {
    /* Programs of the power-line sequencer: TX on, TX off, PA on, PA off.
     * phy_tx_open() checks what they do before it writes them. */
    uint32_t on[PHY_TX_ON_WORDS], off[PHY_TX_OFF_WORDS];
    uint32_t pa_on[PHY_TX_PA_ON_WORDS], pa_off[PHY_TX_PA_OFF_WORDS];
    uint8_t on_count, off_count, pa_on_count, pa_off_count;
    uint8_t cap[2];            /* output tuning, blk 0x6B regs 1 and 2 */
} phy_tx_cal_t;

/* The gain used for every rate, for acknowledgements too. */
typedef struct {
    uint8_t pa;                /* PA gain code, must be PHY_TX_PA */
    int8_t digital;            /* quarter dB, 0 or less */
} phy_tx_gain_t;

typedef enum {
    PHY_TX_UNPROVEN,           /* estimates and datasheets: never enough */
    PHY_TX_BY_DETECTOR,        /* on-chip detector, tone at digital full scale */
    PHY_TX_BY_RECEIVER,        /* a second receiver in a known geometry */
    PHY_TX_BY_SUBSTITUTION,    /* a second receiver, against a reference firmware */
} phy_tx_basis_t;

/* A measurement of one board at exactly this gain. It must hold for every
 * rate, because the hardware picks the rate of an acknowledgement.
 *
 * What ships was measured on one Cardputer ADV and serves all of them, so the
 * bound has PHY_TX_SPREAD on top of the margin. `this_board` leaves it out. It
 * is for a lab build that runs on the very board that was measured. There a
 * chip further than PHY_TX_DRIFT from the evidence is refused.
 *
 * By substitution, the board first sends with a firmware whose power is
 * known, then with this code. `measured` is the reference power plus the
 * difference the receiver saw. This counts only if
 * - board, place, receiver and session are the same for both;
 * - at least two power settings of the reference show that the receiver
 *   follows a change of power by the same number of dB;
 * - `measured` is the maximum over at least 60 frames in all, from at
 *   least three positions. */
typedef struct {
    phy_tx_basis_t basis;
    phy_tx_gain_t gain;
    uint32_t setting;          /* phy_tx_setting() of the phy_tx_cal_t in use */
    uint16_t channels;         /* bit n: channel n */
    int16_t measured;          /* quarter dBm, highest seen, antenna included */
    uint16_t margin;           /* quarter dB */
    uint8_t tsens_raw;         /* phy_t.tsens_raw at the measurement; 0 is no reading */
    /* For substitution only: */
    bool same_setup;           /* board, place, receiver and session */
    uint8_t references;        /* reference power settings that agreed */
    uint8_t positions;
    uint16_t frames;           /* of this code, all positions together */
    bool this_board;           /* lab builds only, see above */
} phy_tx_evidence_t;

typedef struct {
    phy_t *phy;
    phy_tx_gain_t gain;
    phy_tx_evidence_t evidence;
    uint32_t setting;          /* of the phy_tx_cal_t as written */
    uint32_t range[2];         /* sequencer ranges as written */
    unsigned channel;          /* the one it was released on */
    bool released;
    bool cut;                  /* the Wi-Fi domain had to be powered off */
} phy_tx_t;

/* A sum over the sequencer programs and the output tuning. Both change the
 * power, so evidence counts only for the setting it was measured with. */
uint32_t phy_tx_setting(const phy_tx_cal_t *cal);

/* Prepare a started PHY: one gain for every rate, the sequencer programs,
 * neutral IQ and DC. The transmitter is held off on return, whatever the
 * result. `evidence` may be NULL; the path then cannot be released. */
phy_status_t phy_tx_open(phy_tx_t *tx, phy_t *phy, const phy_tx_cal_t *cal, phy_tx_gain_t gain,
                         const phy_tx_evidence_t *evidence);
/* Let the MAC transmit on the channel now tuned. PHY_TX_REFUSED without
 * a vouched power, PHY_CAL_FAILED if a register changed since the set-up. */
phy_status_t phy_tx_release(phy_tx_t *tx);
/* Hold the transmitter off and check that the power lines are zero. If they
 * are not, clear them by hand; if that fails, cut the power of the Wi-Fi
 * domain. Then `cut` is set, and nothing may touch the PHY or the MAC
 * before the next phy_start. Call it before phy_stop, with the MAC's queue
 * idle: a frame in flight can leave a line up, and after clearing by hand
 * the path must be opened again. */
phy_status_t phy_tx_off(phy_tx_t *tx);
/* Retune with the transmitter held off, then release it again if it was
 * released before and the evidence covers the new channel. Use it instead
 * of phy_tune(), after which phy_tx_power() refuses. */
phy_status_t phy_tx_tune(phy_tx_t *tx, unsigned channel);
/* Upper bound of the radiated power in quarter dBm, or PHY_TX_NO_POWER.
 * It reads no register, so the MAC may ask on every poll. The temperature
 * is the last one phy_temperature() read: call that now and then. */
int phy_tx_power(const phy_tx_t *tx, unsigned channel, unsigned rate);
#endif
