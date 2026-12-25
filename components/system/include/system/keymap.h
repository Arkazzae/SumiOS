/* What a key means: from its place on the board to an os_key_t, and the repeat of a key held down.
 * Pure, so it is tested on a computer. Positions and legends are in docs/hardware.md, section 4.2.
 */
#pragma once

#include "board/keyboard.h"
#include "sumios/key.h"

typedef struct {
    bool typing;   /* See os_typing. */
    bool caps;     /* Fn and Shift without another key switch it. */
    bool second;   /* There is a second layout, which Alt and Shift switch in the same way. */
    bool cyrillic; /* It is on. Only for a place that takes text, see targets/s3/layout.h. */
    uint8_t chord; /* Two such keys that are down with nothing else pressed since, or 0. */
    uint8_t held;
    uint16_t codes[KEY_COUNT]; /* What each key meant when it went down, 0 while it is up. */
    uint64_t others;           /* A bit for each of them: it has OS_CYRILLIC. */
    uint8_t repeating;         /* 1 + the key that repeats, or 0. */
    int64_t repeat_at;
} keymap_t;

/* A key went down or up at `now`. False when it means nothing by itself, as Shift does. A release
 * means what its press meant. */
bool keymap_event(keymap_t *m, key_event_t e, int64_t now, os_key_t *out);

/* A repeat that is due at `now`. One at most per call: a late caller gets no burst of them. */
bool keymap_repeat(keymap_t *m, int64_t now, os_key_t *out);

/* When the next repeat is due, or INT64_MAX. */
int64_t keymap_next(const keymap_t *m);
