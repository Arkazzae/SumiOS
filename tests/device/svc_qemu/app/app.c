/* The test app of the QEMU service test: Enter makes the next request of
 * asks.h, Backspace drops it, and the screen shows what came. The test
 * reads the network section of this package and makes its requests. */
#include <stdio.h>
#include <string.h>
#include "sumios.h"
#include "asks.h"

typedef struct {
    int status;
    unsigned next;
    os_http_meta_t meta;
    char answer[513];
} asker_t;

static void open(void *app, int64_t now)
{
    (void)now;
    ((asker_t *)app)->status = 0;
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    asker_t *a = app;
    (void)now;
    if (key->kind != OS_PRESS)
        return false;
    if (key->code == OS_KEY_ENTER && a->status != OS_PENDING) {
        a->status = os_http(&asks[a->next++ % ASKS]);
        return true;
    }
    if (key->code == OS_KEY_BACKSPACE && a->status == OS_PENDING) {
        os_cancel();
        a->status = 0;
        return true;
    }
    return false;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    asker_t *a = app;
    if (a->status == OS_PENDING)
        a->status = os_http_read(a->answer, sizeof a->answer - 1, &a->meta);
    char text[40];
    if (a->status < 0)
        snprintf(text, sizeof text, "%u: %d", a->next, a->status);
    else
        snprintf(text, sizeof text, "%u: %u, %d bytes", a->next, a->meta.status, a->status);
    gfx_clear(s, gfx_rgb(0, 0, 0));
    gfx_style_t style = {os_font(OS_FONT_19_BOLD), GFX_CENTER, 0, {0xFFFF, 255}};
    gfx_text(s, 120, 74, text, strlen(text), &style);
    return a->status == OS_PENDING ? now + 100000 : OS_NEVER;
}

const os_app_t app_asker = {SUMIOS_API, sizeof(asker_t), open, close, key, draw};
