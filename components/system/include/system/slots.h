/* The two copies of the system. An update starts on trial and stays only if it confirms itself.
 * docs/architecture.md describes the whole procedure under "System updates". */
#pragma once

#include <stdbool.h>

/* Call first. If this start is a trial, it ends in a restart into the previous system unless
 * slots_confirm is called in time. */
void slots_start(void);

/* The home screen has drawn its first frame. The system is kept if it still runs 20 s later. */
void slots_confirm(void);

bool slots_on_trial(void);

/* Restarts on purpose, such as after erasing the settings or installing an update. On trial it
 * first waits until this system is kept, so a deliberate restart is not taken for a failure. */
void slots_restart(void);
