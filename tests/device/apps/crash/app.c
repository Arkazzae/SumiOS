/* Crashes when Enter is pressed, by writing to address 0. */
#include "cardos.h"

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
    if (key->code == OS_KEY_ENTER && key->kind == OS_PRESS)
        *(volatile uint32_t *)0 = 1;
    return key->code != OS_KEY_ESC;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)now;
    gfx_clear(s, gfx_rgb(0x20, 0x20, 0x50));
    return OS_NEVER;
}

const os_app_t app_crash = {CARDOS_API, 4, open, close, key, draw};
