/* Espressif's Bluetooth controller from its start to its stop: Bluetooth LE
 * alone, one link and one advertiser, no modem sleep. It speaks HCI through
 * two rings, and vendor/hci.h stands at their other end on CPU0.
 *
 * Wi-Fi and Bluetooth share the modem, so one runs at a time. */
#pragma once
#include "ring.h"

enum {
    VB_RING = 2048,             /* bytes each way */
    /* It takes 20.6 KB in the CPU model, all of it at the start, and 1.9 KB
     * more while the PHY calibrates. A link has not been tried. With less it would fail in the middle of
     * its start, and some of its functions then use what they did not get. */
    VB_HEAP = 24 * 1024,
    VB_NO_HEAP = -1000,         /* no error of the library's */
};

typedef enum { VB_OFF, VB_STARTING, VB_ON, VB_STOPPING, VB_FAILED } vb_state_t;

/* The last step of a start, for a report on one that fails or hangs. */
typedef enum {
    VB_SUPPLY, VB_CLOCK, VB_INIT, VB_PHY, VB_ENABLE, VB_CALLS, VB_RUNS,
    VB_DISABLE, VB_DEINIT, VB_DONE,
} vb_step_t;

typedef struct {
    volatile uint8_t state, step;       /* vb_state_t, vb_step_t */
    int32_t error;                      /* what the library returned at that step, or VB_NO_HEAP */
} vb_facts_t;
extern vb_facts_t vb_facts;

/* ---- CPU0 */

extern vh_ring_t vb_to, vb_from;        /* to the controller and from it */
/* Empties the rings. Before vp_start(). */
void vb_open(void);
/* Tells CPU1 that vb_to has something. */
void vb_kick(void);
/* Asks for the stop. It has happened when the state is VB_OFF. A controller
 * that hangs never gets there: after a time limit take CPU1 off with
 * vp_stop(), and the modem with it. */
void vb_close(void);

/* ---- CPU1 */

/* A task with 4096 bytes of stack and a priority below the controller's 23.
 * Starts the controller, hands it what comes through vb_to until vb_close(),
 * and stops it. By then all memory is back in the heap, and the task ends. */
void vb_task(void *unused);

/* Radio events that ble_mute.c stopped, in a build that keeps off the air. */
extern uint32_t vb_refused;
