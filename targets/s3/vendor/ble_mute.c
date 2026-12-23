/* A build that keeps off the air. Whatever the controller sends or receives is
 * an event of its scheduler, and the linker leads the one call that hands an
 * event to the radio here (--wrap in build_ble.sh), where it ends. */
#include "bluetooth.h"

uint32_t vb_refused;

void __wrap_r_sch_prog_push(const void *event);
void __wrap_r_sch_prog_push(const void *event)
{
    (void)event;
    ++vb_refused;
}
