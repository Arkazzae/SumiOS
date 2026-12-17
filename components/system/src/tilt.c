/* os_tilt: the motion sensor wakes up at the first question and sleeps again when the app ends. */
#include "axes.h"
#include "board/motion.h"
#include "sumios/system.h"
#include "system/services.h"

static bool awake;

bool os_tilt(os_tilt_t *out)
{
    int16_t chip[3];
    app_hold();
    if (!awake)
        awake = motion_start();
    bool ok = awake && motion_read(chip);
    if (ok)
        *out = tilt_from_chip(chip);
    app_release();
    return ok;
}

void tilt_end(void)
{
    if (awake)
        motion_stop();
    awake = false;
}
