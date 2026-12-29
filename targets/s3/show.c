/* Strips are composed while the one before is on the wire. show.h */
#include "show.h"
#include "clock.h"
#include "display.h"

/* Only the host test replaces the registers and the clock. */
#ifdef S3_DISPLAY_TEST
#include "tests/display_model.h"
#else
static inline uint32_t cycles(void)
{
    uint32_t now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(now));
    return now;
}
#endif

enum { STRIPS = 2 };
static _Alignas(16) uint8_t strips[STRIPS * S3_DISPLAY_STRIP];

bool s3_show_start(void)
{
    return s3_display_start(strips, STRIPS);
}

static bool picture(const desktop_t *d, unsigned piece)
{
    for (unsigned x = 0; x < GFX_W; x += S3_DISPLAY_COLUMNS) {
        uint16_t *strip;
        while (!(strip = s3_display_strip()))
            if (!s3_display_poll())
                return false;
        for (unsigned at = 0; at < S3_DISPLAY_COLUMNS; at += piece) {
            if (at)
                s3_display_poll();
            s3_strip(d, x + at, piece, strip + at * GFX_ROWS);
        }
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
    while (s3_display_poll()) {}
    return !s3_display_failed();
}

bool s3_show(const desktop_t *d)
{
    unsigned piece = s3_strip_piece();
    if (!piece)
        return true;
    while (!picture(d, piece))
        if (!s3_display_again())
            return false;
    return true;
}

void *s3_show_lend(size_t *size)
{
    *size = sizeof strips;
    return strips;
}

uint32_t s3_show_crc(const desktop_t *d)
{
    uint16_t *strip = s3_display_strip();
    return strip ? s3_picture_crc(d, strip) : 0;
}
