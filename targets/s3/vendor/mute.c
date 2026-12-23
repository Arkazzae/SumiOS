/* A build that only listens. The linker sends the library's one call that
 * starts a transmission here (--wrap in build.sh), and here it ends. The
 * second lock is in the front end: vr_receive_only in radio.h. */
#include "radio.h"

uint32_t vr_refused;

void __wrap_hal_mac_txq_enable(uint32_t queue);
void __wrap_hal_mac_txq_enable(uint32_t queue)
{
    (void)queue;
    ++vr_refused;
}
