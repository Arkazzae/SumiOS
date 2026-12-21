#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sumios.h"

/* Ends the test with a message when an app breaks a rule of sumios.h. */
void stage_require(bool ok, const char *why);

/* The time of day as files store it: seconds since 1970, 0 when it is not known. */
uint32_t stage_seconds(void);

/* Counts a change to the card for stage_changes(). */
void stage_changed(void);

/* The app that is open, NULL when none is. */
const os_app_t *stage_app(void);

/* True when the app is called `id`. The services reserved for some apps ask. */
bool stage_is(const char *id);

/* Stops the player and forgets its list. */
void stage_play_forget(void);
