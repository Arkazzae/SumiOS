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

#include "strips.h"

enum { STRIPS = 2 };
static _Alignas(16) uint8_t strips[STRIPS * S3_DISPLAY_STRIP];

bool s3_show_start(void)
{
    return s3_display_start(strips, STRIPS);
}

static inline __attribute__((always_inline)) void compose(const void *of, unsigned x, uint16_t *strip)
{
    const desktop_t *d = of;
    unsigned piece = s3_strip_piece();
    for (unsigned at = 0; at < S3_DISPLAY_COLUMNS; at += piece) {
        if (at)
            s3_display_poll();
        s3_strip(d, x + at, piece, strip + at * GFX_ROWS);
    }
}

bool s3_show(const desktop_t *d)
{
    if (!s3_strip_piece())
        return true;
    while (!s3_strips(compose, d, 0, GFX_W))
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
