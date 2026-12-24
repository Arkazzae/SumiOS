/* What the closed driver did, step by step, as short lines for the USB port:
 *
 *     @wifi 48210 link why 2 reason 204 reached 7
 *
 * Milliseconds, a word for the step, and up to three numbers with a word each.
 * No call here takes text or bytes, so a name, an address, a password or a key
 * has no way into a line. README.md says what the numbers mean. CPU0 only.
 *
 * The lines wait until somebody reads them, also after the driver has stopped.
 * When there are too many the oldest go, and the next line says how many. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    VL_MISSED,
    /* The driver (air.c). */
    VL_STARTS, VL_RUNS, VL_POWER, VL_STOPS, VL_OFF, VL_CUT, VL_ERROR, VL_FAULT, VL_PLACE,
    VL_HEAP, VL_STACK, VL_FRAMES, VL_FLASH, VL_BUS,
    /* A try at a network, and its end. */
    VL_JOIN, VL_LINK, VL_ANSWER, VL_SIGNAL, VL_UP,
    /* What follows it (wifi/manager.c, svc/conn.c). */
    VL_SEARCH, VL_ADDRESS, VL_CLOCK, VL_SERVER, VL_FAILED,
    VL_STEPS,
} vl_step_t;

enum {
    VL_LINE = 64,               /* with the end: one packet of the USB port */
    VL_ROOM = 40,               /* steps that wait */
};

void vl_add(uint32_t now, vl_step_t step, int32_t a, int32_t b, int32_t c);
bool vl_waits(void);
/* The next line, or false. */
bool vl_next(char line[VL_LINE]);
