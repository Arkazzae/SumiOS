/* A model of the Bluetooth LE core at the level of its registers and its
 * exchange memory, for ble/peripheral.c. ../radio/notes/ble.md says what is
 * known: measured on a board, read from the library, or only assumed. Each knob
 * below turns one assumption or one bad moment. What the notes get wrong, the
 * model gets wrong too. */
#pragma once
#include "ble_core.h"
#include "../ble/peripheral.h"

typedef struct {
    /* How the core may differ from what the notes assume. */
    unsigned window_unit;    /* us per unit of the window: 1 or 2 */
    unsigned deaf;           /* us after tuning in which no packet is caught */
    bool lingers;            /* an advertising event lasts to its limit */
    bool hides_repeats;      /* no descriptor for a packet sent again */
    bool ignores_when_full;  /* without a buffer not even the acknowledgement counts */
    bool stalls;             /* every other time a near target passes while it is set */
    bool wedges_when_full;   /* no end for an event whose packet left no buffer free */
    bool restarts_clock;     /* a reset sets the core's clock to 0 */
    /* What can go wrong. */
    unsigned latency;        /* half us from a status bit to the handler */
    unsigned hang;           /* events until one never ends */
    unsigned skip;           /* events until the core skips one */
    unsigned fault;          /* events until one ends in an error */
    unsigned forget;         /* events until one neither begins nor says so */
    uint64_t moment;         /* when to call act(), as the task would */
    void (*act)(void);
    bool stuck_reset, stopped_clock, deaf_mapping, wrong_core, ignores_abort;
    bool overrun;            /* the next packet writes past its buffer */
    bool no_power, no_fill, no_vouch, software_tunes;
    int power;               /* what the PHY vouches for, quarter dBm */

    /* What the test may look at. The first four must stay 0. */
    unsigned loud;           /* sent without the PHY's word, or other than set up */
    unsigned foreign;        /* a register the driver has no business with */
    unsigned unmapped;       /* exchange memory outside the mapping */
    unsigned left;           /* a late event was left armed, or an abort asked for */
    unsigned kicks, sent, late, resets, unheard;
    unsigned settings;       /* of the timer */
    unsigned cut;            /* resets in an event with the transmitter not held off */
    bool vouched, silent;

    /* Inside. */
    uint64_t now;            /* half us */
    uint64_t base;           /* half slots, added to the clock */
    uint32_t regs[0x400 / 4], arbiter, path, top, agc_base, ladder, hop;
    unsigned held;
    bool serving, timing;
    uint64_t timer_at, raised;
    bool scheduled, active, armed, hanging, aborted;
    uint64_t opening, close, limit, expected;
    uint16_t entry, cs, ring, send;
    uint8_t channel, bad;
    bool synced, more;
} registers_t;

extern registers_t hw;
extern uint32_t registers_epoch; /* half slots: the core's clock after the next reset */
extern ble_peripheral_t driver;
extern ble_peripheral_memory_t driver_memory;
/* A core after power-on whose knobs are as the notes assume. */
void registers_reset(void);
ble_peripheral_config_t registers_config(ble_ll_t *ll);
void registers_run(uint64_t half_us);
/* The core can neither reach memory nor run an event, the PHY is silent and
 * no key is left. */
bool registers_off(void);
