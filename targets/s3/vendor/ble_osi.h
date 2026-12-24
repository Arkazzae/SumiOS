/* What the closed Bluetooth library asks of an operating system, on the kernel
 * and the heap of this folder. The table stays in the flash: the library only
 * reads it. */
#pragma once
#include "ble_abi.h"

extern const ba_osi_t vb_osi;

typedef struct {
    uint32_t interrupts;        /* requests for one that the CPU cannot give */
    uint32_t asleep;            /* calls that belong to the modem's sleep, which is off */
    /* Assertions. A fatal one runs into a fault on purpose (vp_fault has the
     * place), any other goes on. */
    uint32_t failed;
    const void *failed_at;      /* where the last one returned to */
} vb_osi_facts_t;
extern vb_osi_facts_t vb_osi_facts;

/* Takes back every interrupt. The library frees its own when it stops; this
 * is for a start that failed half way. */
void vb_osi_clear(void);
