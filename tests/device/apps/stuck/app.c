/* Stops answering when Enter is pressed: it computes forever and never calls the system. */
#include "sumios.h"

static void open(void *app, int64_t now)
{
    (void)app, (void)now;
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    volatile uint32_t *spins = app;
    (void)now;
    if (key->code == OS_KEY_ENTER && key->kind == OS_PRESS)
        for (;;)
            ++*spins;
    return key->code != OS_KEY_ESC;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)now;
    gfx_clear(s, gfx_rgb(0x50, 0x20, 0x20));
    return OS_NEVER;
}

const os_app_t app_stuck = {SUMIOS_API, sizeof(uint32_t), open, close, key, draw};
