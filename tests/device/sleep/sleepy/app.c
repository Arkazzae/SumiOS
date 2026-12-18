/* Takes every key and does nothing with it, so that the test sees which keys reach an app. L leaves
 * a card that counts for 40 s, without an alert, so that nothing plays at its end. */
#include "sumios.h"

#define CARD_US (40 * 1000 * 1000LL)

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
    (void)app;
    if (key->code == 'l' && key->kind == OS_PRESS)
        os_card(&(os_card_t){"Sleepy", "Counts", NULL, gfx_rgb(0x20, 0x60, 0xa0), now,
                             now + CARD_US, NULL});
    return key->code != OS_KEY_ESC;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)now;
    gfx_clear(s, gfx_rgb(0x20, 0x50, 0x20));
    return OS_NEVER;
}

const os_app_t app_sleepy = {SUMIOS_API, 0, open, close, key, draw};
