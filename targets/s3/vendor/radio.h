/* The modem under Espressif's closed libraries: its supply, clocks and
 * resets, and the start of the PHY library. All of it runs on CPU1, in the
 * tasks of the driver, but for vr_cut(). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* From a task, before the library starts and after it has stopped. */
void vr_supply(bool on);
/* From CPU0, once CPU1 is in its reset and wherever it was: takes the supply
 * away, and what the PHY had switched on outside the modem. The next
 * vr_supply(true) starts as if nothing had been. */
void vr_cut(void);

/* Set before the PHY starts: it serves Bluetooth and not Wi-Fi. */
extern bool vr_bluetooth;

/* Set before the first start of the PHY: once it has calibrated, the
 * transmitter is forced off in the front end and its amplifier kept closed,
 * and so again after every start, every reset of the MAC and every change of
 * the channel. Reception does not need either. The calibration itself is not
 * covered: it sends short test tones into the transmit path. */
extern bool vr_receive_only;
/* Whether both still hold, and to make them. */
bool vr_transmitter_off(void);
void vr_hold(void);

/* How far the PHY's start has come, for a report on one that hangs. */
enum { VR_OFF, VR_CLOCKS, VR_CALIBRATING, VR_ENABLING, VR_ON, VR_STOPPING };

typedef struct {
    uint32_t calibrations, starts, stops;
    uint32_t calibration_us;
    int32_t result;             /* of the last calibration: 1 if the data given to it failed
                                 * their check, as empty ones do, which is no error */
    bool failed;                /* no memory for it */
    volatile uint8_t at;        /* VR_ */
    volatile bool held;         /* receive only: from the PHY's start to its stop */
} vr_facts_t;
extern vr_facts_t vr_facts;

/* Transmissions that a build which only listens has refused (mute.c). */
extern uint32_t vr_refused;
