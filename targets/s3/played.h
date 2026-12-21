#pragma once

#include <stdint.h>

/* The time each game was played, as in the release: from open to close
 * without the time the screen was dark, saved once when it has closed, so
 * that playing never waits for flash. */
typedef struct {
    char game[16]; /* In front now, empty for none. */
    int64_t opened, dark;
} s3_played_t;

/* After each pass: the game in front, empty without one, and awake_dark_us. */
void s3_played_step(s3_played_t *p, const char *game, int64_t now, int64_t dark);
/* Seconds, 0 before the first time. */
uint32_t s3_played_seconds(const char *game);
