/* What the two CPUs must not do at the same time, once CPU1 runs a closed
 * radio driver: change the flash, and use the analog bus. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* ---- The flash
 *
 * Both CPUs read it through the same caches. These are off while it is
 * erased, written or read past them, and while its map changes. CPU0 does all
 * of that, and asks CPU1 first: an interrupt of level 1, so that the driver is
 * never stopped inside a critical section or an interrupt of its own. CPU1
 * then stands still in internal RAM, with its interrupts masked. That of
 * vp_ask() has level 5 and still gets through.
 *
 * vx_hold() returns when CPU1 reads no flash. It stands, or it is in reset, or
 * a fault or vp_ask() has halted it. If it does none of that for VX_PATIENCE,
 * its driver hangs: CPU0 puts it and the modem into reset, and vp_fault says
 * VP_DEAF. So the caller never fails because of the radio.
 *
 * Holds may nest. What stands between hold and release runs with the caches
 * off, so both functions and all they call lie in internal RAM (ramcheck.py). */
enum { VX_PATIENCE = 4800000 };         /* cycles of CPU0: 20 ms at 240 MHz */
void vx_hold(void);
void vx_release(void);
/* On CPU1, from its interrupt: until nobody asks any more. */
void vx_stand(void);

/* ---- The analog bus and the converters behind it
 *
 * One lock for both CPUs. The PHY library takes it for each of its commands
 * on the bus (phy_i2c_enter_critical), the battery and the random source on
 * CPU0 for as long as they need a setting to stay. */

/* CPU0. False if CPU1 kept it for that many cycles of CPU0. Takes nest. */
bool vx_bus_try(uint32_t cycles);
void vx_bus_give(void);
/* CPU1. Also masks its interrupts, and nests. Waits for CPU0, which holds it
 * for 0.1 ms at most, and for 2.5 ms while the radio is off. */
void vx_bus_enter(void);
void vx_bus_leave(void);

/* The converters' power has one switch and two users. Under the lock. */
enum { VX_BATTERY = 1, VX_PHY = 2 };
void vx_converters(unsigned who, bool on);

/* What the PHY does, for the random source: with the radio on, its noise
 * feeds the chip's generator and the converters are not to be touched. */
enum { VX_RADIO_OFF, VX_RADIO_TURNS, VX_RADIO_ON, VX_RADIO = 3 };
void vx_radio(unsigned state);          /* CPU1 */
/* The bits of VX_RADIO are the state, the others count its changes. So the
 * same number means that nothing has changed in between. */
uint32_t vx_radio_state(void);

/* From vp_start(), vp_stop() and vp_ask() on CPU0: whether CPU1 runs. */
void vx_cpu1(bool runs);

/* The longest of each, in cycles of the CPU that waited or held. */
typedef struct {
    uint32_t holds;             /* times that CPU1 was asked to stand still */
    uint32_t answer, still;     /* until it stood, and until it was let go */
    uint32_t bus, held;         /* CPU1 waited for the bus, and held it */
    uint32_t missed;            /* times that CPU0 did not get the bus */
    uint32_t lost;              /* times that CPU1 was given up */
} vx_facts_t;
extern vx_facts_t vx_facts;
