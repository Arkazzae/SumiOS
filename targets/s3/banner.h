/* A sheet across the top for a few seconds, with a sign, a title and a line,
 * over whatever the picture is. An open app does not know of it. */
#pragma once

#include "desktop.h"

/* Shows it from the next picture on, for four seconds. A later one takes its
 * place. The texts are copied, at most 47 bytes of each, cut at a whole
 * character. `icon` is a path as packages have it (gfx/path.h) that stays
 * readable meanwhile, or NULL for no tile. Without a line the title stands in
 * the middle.
 * The caller has the next picture drawn, as dispatch_event does for a key. */
void s3_banner(desktop_t *d, const uint8_t *icon, const char *title, const char *line);
/* Draws the part of it that lies in a finished strip, as s3_badge does.
 * Nothing once its time is over, nor while the badge of the layout shows: they
 * have one place and one grey. Its time goes on meanwhile. */
void s3_banner_strip(const desktop_t *d, unsigned x, unsigned columns, uint16_t *strip);
