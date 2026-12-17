/* What the system keeps across restarts, in the `settings` partition. */
#pragma once

#include <stdint.h>

#include "shell/shell.h"

typedef shell_settings_t settings_t;

/* The stored settings. Anything missing or unreadable gets its default. A device that stored
 * settings before the first start existed counts as set up. */
void settings_load(settings_t *s);

/* Keeps them to be stored once they have stood still for a second. */
void settings_save(const settings_t *s, int64_t now);

/* Stores what has waited long enough. Returns when to call it again, INT64_MAX for never. */
int64_t settings_flush(int64_t now);

/* The settings as last saved, for the parts of the system that follow them. */
const settings_t *settings_current(void);

/* Forgets the settings and the values of every app, so that the next start is a first start. Then
 * nothing is stored until a restart. */
void settings_erase(void);
