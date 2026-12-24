/* Bluetooth's controller as the rest of the system starts and stops it. All of
 * it runs on CPU0.
 *
 * The library waits for its hardware, and its stop for its own task, without
 * any limit. So the limits are here. When one passes, when CPU1 runs into a
 * fault or the adapter gives up, CPU1 goes into its reset and the modem loses
 * its supply, whatever they were doing. An orderly stop ends the same way.
 * Then a new start may follow at once: it finds nothing of the last one. */
#pragma once
#include "hci.h"
#include <stddef.h>

enum {
    /* For the start until the controller takes commands, and for the stop. In
     * the CPU model they take 36 and 1 ms, 32 of them the calibration as the
     * board has timed it. The library's own stop gives up after 10 s at best. */
    VW_LIMIT_MS = 2000,
    VW_LOOK_MS = 10,            /* CPU1 has no way to say that something came */
};

typedef enum { VW_OFF, VW_STARTING, VW_ON, VW_STOPPING } vw_state_t;

typedef enum {
    VW_FINE,                    /* an orderly stop, or vw_cut() */
    VW_LATE,                    /* the start or the stop, in `step` */
    VW_FAULT,                   /* CPU1 stopped in `step`, vp_fault has the rest */
    VW_FAILED,                  /* the library refused to start: `step` and `error` */
    VW_BROKEN,                  /* the adapter gave up, its own facts say why */
} vw_reason_t;

typedef struct {
    uint8_t state;
    uint8_t reason, during, step;       /* of the last end: vw_reason_t, its state then, and
                                         * bluetooth.h's vb_step_t */
    int32_t error;
    uint32_t cuts;              /* ends that were not orderly */
} vw_facts_t;
extern vw_facts_t vw_facts;

/* Called at every end, before anything is taken away. CPU1 stands where it
 * is, or idles, and vp_ask() can still tell where. May be NULL. */
extern void (*vw_last_look)(void);

/* Everything here is off. `memory`, for the rings and the library's heap, is the
 * controller's own until the state is VW_OFF again, and comes back wiped, as do
 * the static data of the library: they have held keys. `adapter` is for
 * ble_init(), and the host may begin once the state is VW_ON. */
void vw_start(vh_t *adapter, ble_host_t *host, void *memory, size_t size, uint32_t cycles_per_us, uint32_t now);
/* Takes in what came from the controller and looks at the time. Call it again
 * after as many ms as it returned, or sooner. */
uint32_t vw_poll(uint32_t now);
/* Whether something is there for vw_poll() before that. */
bool vw_waits(void);
/* Asks for an orderly stop. It has happened when the state is VW_OFF. */
void vw_stop(uint32_t now);
/* Off before this returns. A link that was up times out at the other end. */
void vw_cut(void);
