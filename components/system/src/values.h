/* What apps save with os_save, in the `settings` partition, one namespace per app.
 *
 * Flash stands still while it is written, so os_save keeps values in `room`, part of the app's
 * memory, and the screen task writes them when nothing moves and when the app closes. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { VALUES_ROOM = 2048 };

void values_start(uint8_t *room, const char *id);

/* Writes what waits. Only while no call of the app runs. */
void values_flush(void);

bool values_waiting(void);
