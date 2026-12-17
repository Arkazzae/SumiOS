/* Stops answering when Enter is pressed: it calls the system again and again, and is outside of it
 * for a few instructions between two calls of many milliseconds. */
#include <stdio.h>

#include "cardos.h"

typedef struct {
    int width;
    char text[8];
} busy_t;

static void open(void *app, int64_t now)
{
    busy_t *b = app;
    (void)now;
    b->width = 1000000; /* Characters that are counted, and not kept. */
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    busy_t *b = app;
    (void)now;
    if (key->code == OS_KEY_ENTER && key->kind == OS_PRESS)
        for (;;)
            snprintf(b->text, sizeof b->text, "%*d", b->width, 1);
    return key->code != OS_KEY_ESC;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)now;
    gfx_clear(s, gfx_rgb(0x20, 0x20, 0x50));
    return OS_NEVER;
}

const os_app_t app_busy = {CARDOS_API, sizeof(busy_t), open, close, key, draw};
