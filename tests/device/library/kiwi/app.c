/* Draws one picture and closes on Esc. It saves nothing and plays nothing, so the test leaves no
 * trace of it. */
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
    (void)app, (void)now;
    return key->code != OS_KEY_ESC;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)now;
    gfx_clear(s, gfx_rgb(0x30, 0x60, 0x20));
    return OS_NEVER;
}

const os_app_t app_kiwi = {SUMIOS_API, 4, open, close, key, draw};
