/* The live screen for the web (section 5 of the portal's HTTP contract), made from the groups of
 * columns the screen sends to the panel.
 *
 * There is no copy of the whole picture. Each group is taken as gfx_stream left it, before it goes
 * to the panel: column after column, PORTAL_SCREEN_STRIDE pixels each, RGB565 in native byte
 * order, the last pixel of each column outside the glass and never looked at. A small hash per 8
 * columns says what changed since the browser saw it. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PORTAL_SCREEN_W = 240,
    PORTAL_SCREEN_ROWS = 135,   /* Pixels of a column on the glass, and in a message. */
    PORTAL_SCREEN_STRIDE = 136, /* Pixels of a column in the panel's buffer. */
    PORTAL_SCREEN_GROUP = 16,   /* The most columns in one message. */
    PORTAL_SCREEN_HEAD = 4,     /* 1, x, n and the format. */
    PORTAL_SCREEN_UNIT = 8,     /* Columns under one hash. Groups start at multiples of it. */
    PORTAL_SCREEN_UNITS = PORTAL_SCREEN_W / PORTAL_SCREEN_UNIT,
    /* The longest message: runs are only sent when they are shorter than the raw pixels. */
    PORTAL_SCREEN_MAX = PORTAL_SCREEN_HEAD + PORTAL_SCREEN_GROUP * PORTAL_SCREEN_ROWS * 2,
    PORTAL_SCREEN_RAW = 0,
    PORTAL_SCREEN_RUNS = 1,
    PORTAL_SCREEN_FRAME_END = 2, /* The whole message, one byte. */
};

/* The longest message for `n` columns. */
#define PORTAL_SCREEN_SIZE(n) (PORTAL_SCREEN_HEAD + (size_t)(n) * PORTAL_SCREEN_ROWS * 2)

/* The group message for columns x to x + n - 1, with `pixels` holding n columns from x: in runs
 * when that is shorter, else raw. `out` has room for PORTAL_SCREEN_SIZE(n) bytes. Returns the
 * length, or 0 when x and n are out of range (n from 1 to 16, x + n at most 240). */
size_t portal_screen_group(uint8_t *out, int x, int n, const uint16_t *pixels);

/* What the browser was last sent, as a hash per 8 columns. */
typedef struct {
    uint32_t hash[PORTAL_SCREEN_UNITS];
    uint32_t known; /* Bit u: hash[u] is what the browser has. */
} portal_tracker_t;

/* The browser has nothing of columns x to x + n - 1, such as a new viewer, or a group that was
 * dropped: they count as changed the next time they come. */
void portal_tracker_forget(portal_tracker_t *t, int x, int n);

/* Of a group as for portal_screen_group, the columns that changed since they were last seen,
 * from the first to the last that changed: `from` and `count`. False when none did. Takes the new
 * hashes as what the browser has, so a message that is then not sent needs portal_tracker_forget.
 * Columns that do not fill a unit of 8 are always changed and are not remembered. */
bool portal_tracker_changed(portal_tracker_t *t, int x, int n, const uint16_t *pixels, int *from,
                            int *count);
