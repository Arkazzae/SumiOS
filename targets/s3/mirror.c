#include "mirror.h"

#include "display.h"
#include "shot.h"
#include "show.h"

enum { STRIP = S3_MIRROR_COLUMNS * GFX_ROWS * 2 };

/* One word, as the plan of the RAM has no more left for small static data: the
 * desktop whose picture stands with two bits about it. Without a picture it
 * says whether the panel is off. */
enum { SECRET = 1, FRESH = 2, BITS = 3, DARK = 1 };
_Static_assert(_Alignof(desktop_t) > BITS, "the bits lie below the address");
static uintptr_t m;

static const desktop_t *shown(void)
{
    return (const desktop_t *)(m & ~(uintptr_t)BITS);
}

void s3_mirror_shown(const desktop_t *d)
{
    m = s3_strip_piece() ? (uintptr_t)d | FRESH | (s3_private(d) ? SECRET : 0) : 0;
}

void s3_mirror_moved(void)
{
    m = 0;
}

void s3_mirror_dark(void)
{
    m = DARK;
}

s3_mirror_t s3_mirror(void)
{
    if (m == DARK)
        return S3_MIRROR_DARK;
    if (!m || s3_shot_busy()) /* The screenshot has the strips. */
        return S3_MIRROR_WAITS;
    /* Private when it was drawn, or since. */
    return m & SECRET || s3_private(shown()) ? S3_MIRROR_PRIVATE : S3_MIRROR_SHOWS;
}

bool s3_mirror_fresh(void)
{
    bool fresh = shown() && m & FRESH;
    if (fresh)
        m &= ~(uintptr_t)FRESH;
    return fresh;
}

const uint16_t *s3_mirror_strip(unsigned x, uint8_t **rest, size_t *size)
{
    uint8_t *strips = s3_show_lend(size);
    *rest = strips + STRIP;
    *size -= STRIP;
    s3_strip(shown(), x, S3_MIRROR_COLUMNS, (uint16_t *)(void *)strips);
    return (const uint16_t *)(const void *)strips;
}
