/* The code of both fixtures. It follows the constants, so in the wide one
 * it runs from the last page and reads every page before it. */
#include "sumios/app.h"

static void open(void *app, int64_t now)
{
    (void)now;
    fixture_t *f = app;
    const uint32_t *volatile words = table;
    uint32_t sum = 0;
    for (uint32_t i = 0; i < WORDS; ++i)
        sum = sum * 31 + words[i];
    f->sum = sum;
    f->last = words[WORDS - 1];
    f->end = &table[WORDS - 1];
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)app, (void)k, (void)now;
    return false;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)s, (void)now;
    return ((const fixture_t *)app)->sum;
}
