/* When the screen dims and goes dark, and which keys it lets through. Pure, so it is tested on a
 * computer: the screen task gives it the time and the facts, and sets the backlight it says. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sumios/key.h"

#define AWAKE_DIM_US (10 * 1000 * 1000LL) /* The screen dims this long before it goes dark. */

typedef enum { AWAKE_LIT, AWAKE_DIMMED, AWAKE_DARK } awake_state_t;

typedef struct {
    int64_t since;   /* The last key, or when the app in front stopped keeping the screen on. */
    uint8_t state;   /* awake_state_t */
    uint16_t waking; /* The key that lit the screen, until it is released, else 0. */
    int64_t dark_from, dark_total; /* When it went dark last, and how long it was dark before. */
} awake_t;

typedef struct {
    int64_t off;  /* How long the screen stays on without a key, INT64_MAX for always. */
    int64_t held; /* Until when the app in front keeps it on, INT64_MAX for as long as it plays. */
    bool game;    /* The app in front is a game: it stays on twice as long. */
} awake_facts_t;

/* The state at `now`, and in `next` when it changes unless something else happens first. A dark
 * screen stays dark until a key or awake_touch. */
awake_state_t awake_at(awake_t *a, int64_t now, const awake_facts_t *f, int64_t *next);

/* A key at `now`. Says whether it goes on to the shell or the app: the press, repeats and release
 * of the key that lights a dark screen do not. */
bool awake_key(awake_t *a, os_key_t key, int64_t now);

/* Somebody is there without a key, as with G0. Says whether the screen was dark. */
bool awake_touch(awake_t *a, int64_t now);

/* How long the screen was dark in all, up to `now`. A game is not played meanwhile, though it
 * runs: the time played leaves it out. A dimmed screen still counts as play. */
int64_t awake_dark_us(const awake_t *a, int64_t now);

/* The backlight for a state, from `full`, the level of the settings: 0 to 255, as panel_backlight
 * takes it. */
uint8_t awake_level(awake_state_t state, uint8_t full);
