/* The closed Wi-Fi driver as the rest of the system meets it, on CPU0. It docks
 * where our own radio does: air.c has the calls of wifi/station.h and fills in
 * the s3_wifi_radio_t of wifi/manager.h, and the manager above is the same for
 * both. Below are the rings of network.h. Nothing here waits.
 *
 * The library waits for its hardware without any limit. So the limits are here.
 * When one passes, when CPU1 runs into a fault or the rings lose a word, CPU1
 * goes into its reset and the modem loses its supply, whatever they were doing.
 * An orderly stop ends the same way, and either wipes the memory and the static
 * data of the library: they have held keys. A new start may follow at once and
 * finds nothing of the last one. */
#pragma once
#include "../wifi/manager.h"
#include "../wifi/station.h"

enum {
    VA_START_MS = 3000,         /* until the driver is on, its calibration among it */
    VA_SILENT_MS = 3000,        /* without a beat of vn_task */
    VA_STOP_MS = 600,           /* 200 of them for the goodbye. The arena waits for 1000. */
    VA_JOIN_MS = 18000,         /* for all attempts at one network */
    VA_LOOK_MS = 10,            /* between two turns while it starts or stops */
    /* A turn counts for no more, so that a flash that is erased meanwhile, which
     * holds up both CPUs, says nothing against the driver. */
    VA_TURN_MS = 250,
};

typedef enum { VA_OFF, VA_STARTING, VA_ON, VA_STOPPING } va_state_t;
typedef enum {
    VA_FINE,                    /* an orderly stop */
    VA_LATE,                    /* a limit passed */
    VA_FAULT,                   /* CPU1 stopped: vp_fault has the rest */
    VA_FAILED,                  /* the library refused to start: `step` and `error` */
    VA_LOST,                    /* a ring was full where it cannot be */
} va_reason_t;

typedef struct {
    uint8_t state;
    uint8_t reason, during, step;   /* of the last end: va_reason_t, its state then, and VS_ of station.h */
    int32_t error;                  /* the library's */
    uint32_t cuts;                  /* ends that were not orderly */
} va_facts_t;
extern va_facts_t va_facts;

/* What the manager needs. `memory`, 16-byte aligned, is the driver's alone from
 * a start until the state is VA_OFF again. */
void va_init(s3_wifi_radio_t *radio, const uint8_t mac[6], uint32_t (*milliseconds)(void *), void *memory,
             size_t size);
/* Before every turn of the manager. False once after the driver has stopped
 * working while it was on: s3_wifi_broken(). */
bool va_turn(uint32_t now);
