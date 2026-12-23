/* The supplicant's timers, with an end. Theirs keeps its mutex for the next
 * start, but the driver's heap does not outlive the radio: the next start would
 * lock whatever lies there then. */
#include "port/eloop.c"
#include "../port.h"

void wpa_loop_end(void)
{
    if (eloop_data_lock)
        os_mutex_delete(eloop_data_lock);
    eloop_data_lock = NULL;
}
