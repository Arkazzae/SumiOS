#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Ends the test with a message when an app breaks a rule of cardos.h. */
void stage_require(bool ok, const char *why);

/* The time of day as files store it: seconds since 1970, 0 when it is not known. */
uint32_t stage_seconds(void);

/* Counts a change to the card for stage_changes(). */
void stage_changed(void);
