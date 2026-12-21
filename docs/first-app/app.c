#include <stdio.h>

#include "sumios.h"

enum { MOVE = 250000 }; /* Microseconds. */

typedef struct {
    int count, before;
    int64_t changed;
} tally_t;

static void open(void *app, int64_t now)
{
    tally_t *t = app;
    (void)now;
    os_load("count", &t->count, sizeof t->count);
    t->before = t->count;
}

static void close(void *app)
{
    tally_t *t = app;
    os_save("count", &t->count, sizeof t->count);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    tally_t *t = app;
    int step = key->code == OS_KEY_ENTER ? 1 : key->code == OS_KEY_BACKSPACE ? -1 : 0;
    if (!step)
        return false;
    if (key->kind != OS_RELEASE && t->count + step >= 0) {
        t->before = t->count;
        t->count += step;
        t->changed = now;
    }
    return true;
}

/* How much of the ring `count` fills, in 1/65536 of a turn. Ten is a full ring. */
static int32_t ring(int count)
{
    return count ? ((count - 1) % 10 + 1) * 65536 / 10 : 0;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    tally_t *t = app;
    uint16_t white = gfx_rgb(255, 255, 255), green = gfx_rgb(80, 220, 140);
    int64_t past = now - t->changed < MOVE ? now - t->changed : MOVE;
    int32_t from = ring(t->before), to = ring(t->count);
    int32_t sweep = from + (int32_t)((to - from) * past / MOVE);

    char text[16];
    snprintf(text, sizeof text, "%d", t->count);
    gfx_number_style_t style = {GFX_FX(48), GFX_CENTER, false, {white, 255}};
    gfx_clear(s, gfx_rgb(16, 58, 42));
    gfx_arc(s, GFX_FX(120), GFX_FX(67), GFX_FX(54), GFX_FX(8), 0, 65536, (gfx_ink_t){white, 40});
    if (sweep)
        gfx_arc(s, GFX_FX(120), GFX_FX(67), GFX_FX(54), GFX_FX(8), 0, sweep,
                (gfx_ink_t){green, 255});
    gfx_number(s, GFX_FX(120), GFX_FX(84), text, &style);
    return past < MOVE ? now : OS_NEVER;
}

const os_app_t app_tally = {SUMIOS_API, sizeof(tally_t), open, close, key, draw};
