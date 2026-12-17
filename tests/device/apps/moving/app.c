/* Fills the whole screen every frame, so that every frame is sent in full. When it opens it times
 * 1000 calls of gfx_grey through its stub, and 1000 straight through the system's table, and saves
 * both as "cycles". */
#include "sumios.h"
#include "package.h"

typedef struct {
    uint32_t sum;
} moving_t;

static uint32_t cycles(void)
{
    uint32_t c;
    __asm__ volatile("rsr.ccount %0" : "=a"(c));
    return c;
}

static void open(void *app, int64_t now)
{
    moving_t *m = app;
    (void)now;
    uint16_t (*grey)(uint8_t) = (uint16_t(*)(uint8_t))(*(os_table_t **)OS_TABLE_AT)->functions[1];
    uint32_t spent[2], start = cycles();
    for (unsigned i = 0; i < 1000; i++)
        m->sum += gfx_grey((uint8_t)(i & 15));
    spent[0] = cycles() - start;
    start = cycles();
    for (unsigned i = 0; i < 1000; i++)
        m->sum += grey((uint8_t)(i & 15));
    spent[1] = cycles() - start;
    os_save("cycles", spent, sizeof spent);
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
    (void)app;
    int x = (int)(now / 4000 % GFX_W);
    gfx_clear(s, gfx_rgb(0x10, 0x3A, 0x2A));
    gfx_rect(s, x, 0, 16, GFX_H, (gfx_ink_t){0xFFFF, 255});
    return now;
}

const os_app_t app_moving = {SUMIOS_API, sizeof(moving_t), open, close, key, draw};
