#include "system.h"
#include "start.h"
#include "../card/apps.h"

void s3_guest_start(void)
{
    guest_record_t r;
    guest_tidy(&s3_guest_io);
    guest_state_t state = guest_look(&s3_guest_io, &r);
    s3_guest_there = state == GUEST_HERE || state == GUEST_GOING;
    s3_apps_taken(s3_guest_there ? guest_pages(&r) : 0);
}

#ifdef __XTENSA__
/* An image without the home screen has no PIN either. */
__attribute__((weak)) bool s3_guest_locked(void) { return false; }
#endif

bool s3_guest_open(void)
{
    extern __attribute__((noreturn)) void s3_restart(void);
    guest_record_t r;
    const ota_running_t *system = OTA_RUNNING;
    if (s3_guest_locked() || system->slot != OTA_A || (system->state != OTA_STABLE && system->state != OTA_FACTORY) ||
        guest_look(&s3_guest_io, &r) != GUEST_HERE)
        return false;
    s3_guest_ask();
    s3_restart();
}
