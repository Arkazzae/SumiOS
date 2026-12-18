/* The hook of the live screen in the screen's own sending (section 5 of the portal's contract).
 *
 * The screen calls portal_live_group for every group of columns it has drawn, before the group goes
 * to the panel, and only while portal_watched() says that a browser watches. The group is read
 * where it lies, so the call returns before the panel needs the buffer. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* How many browsers watch. A plain byte, so the screen pays one load per group when nobody does. */
extern volatile uint8_t portal_watching;

static inline bool portal_watched(void)
{
    return portal_watching != 0;
}

/* Columns x to x + n - 1 as gfx_stream left them for the panel. `last` ends the picture. */
void portal_live_group(int x, int n, const uint16_t *pixels, bool last);

/* Columns the browsers miss, which the screen sends again when it can: x0 to x1. Asked for at most
 * 15 times a second, and again later when the screen could not send them now. */
bool portal_live_wanted(int *x0, int *x1);
