/* What the system keeps across restarts, in the `settings` partition. */
#pragma once

#include <stdint.h>

typedef struct {
    uint8_t brightness; /* 1 to 10. */
    char language[3];   /* Two lower case letters, such as "pl". */
} settings_t;

/* The stored settings. Anything missing or unreadable gets its default. */
void settings_load(settings_t *s);

/* Keeps them to be stored once they have stood still for a second. */
void settings_save(const settings_t *s, int64_t now);

/* Stores what has waited long enough. Returns when to call it again, INT64_MAX for never. */
int64_t settings_flush(int64_t now);
