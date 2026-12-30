/* A picture through the strips of display.h, for whoever composes it: show.c on
 * CPU0, and send.c on CPU0 and then on CPU1. Included after `cycles`. */
#pragma once

#include "clock.h"
#include "display.h"

/* Sixteen columns from `x`, from what `of` points to. */
typedef void s3_compose_t(const void *of, unsigned x, uint16_t *strip);

/* A region can leave an equal margin untouched on both sides. The
 * opening part sets the panel window and the closing part waits for the
 * last strip. At hand-over two strips may still be queued. Keep the two
 * parts inlined so ramcheck can follow CPU1 without a callback. */
static inline __attribute__((always_inline)) bool s3_region(
    s3_compose_t *compose, const void *of, unsigned x, unsigned end, unsigned margin, bool open, bool close)
{
    for (; x < end; x += S3_DISPLAY_COLUMNS) {
        uint16_t *strip;
        while (!(strip = s3_display_strip()))
            if (!s3_display_poll())
                return false;
        compose(of, x, strip);
        /* The window is asked for with the first strip ready, as the
         * refresh does not wait for a late start. */
        if (open && x == margin) {
            int us;
            while ((us = s3_display_window(margin, GFX_W - 2 * margin)) > 0)
                for (uint32_t from = cycles(); cycles() - from < (uint32_t)us * s3_ticks_us;) {}
            if (us < 0)
                return false;
        }
        if (!s3_display_send(S3_DISPLAY_COLUMNS))
            return false;
    }
    if (close)
        while (s3_display_poll()) {}
    return !s3_display_failed();
}

static inline __attribute__((always_inline)) bool s3_strips(s3_compose_t *compose, const void *of, unsigned x, unsigned end)
{
    return s3_region(compose, of, x, end, 0, x == 0, end == GFX_W);
}
