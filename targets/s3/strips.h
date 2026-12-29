/* A picture through the strips of display.h, for whoever composes it: show.c on
 * CPU0, and send.c on CPU0 and then on CPU1. Included after `cycles`. */
#pragma once

#include "clock.h"
#include "display.h"

/* Sixteen columns from `x`, from what `of` points to. */
typedef void s3_compose_t(const void *of, unsigned x, uint16_t *strip);

/* The columns from `x` up to `end`. From 0 it starts the picture, up to GFX_W it
 * waits until all of it has left. Between two parts of a picture the last two
 * strips are still queued. False if the picture failed.
 *
 * Inlined, so that no call goes through a pointer: ramcheck.py follows CPU1. */
static inline __attribute__((always_inline)) bool s3_strips(s3_compose_t *compose, const void *of, unsigned x, unsigned end)
{
    for (; x < end; x += S3_DISPLAY_COLUMNS) {
        uint16_t *strip;
        while (!(strip = s3_display_strip()))
            if (!s3_display_poll())
                return false;
        compose(of, x, strip);
        /* The window is asked for with the first strip ready, as the
         * refresh does not wait for a late start. */
        if (!x) {
            int us;
            while ((us = s3_display_window(0, GFX_W)) > 0)
                for (uint32_t from = cycles(); cycles() - from < (uint32_t)us * s3_ticks_us;) {}
            if (us < 0)
                return false;
        }
        if (!s3_display_send(S3_DISPLAY_COLUMNS))
            return false;
    }
    if (end == GFX_W)
        while (s3_display_poll()) {}
    return !s3_display_failed();
}
