/* Fills the whole screen every frame, so that every frame is sent in full. When it opens it times
 * 1000 calls of gfx_grey through its stub, and 1000 straight through the system's table, and saves
 * both as "cycles", with how often it opened and how often a saved value was not as it should be.
 */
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

/* "gone" is saved one time and forgotten the next, and each time is written when the app closes,
 * so every other time it has to come back from flash and every other time it must not. */
static void values(uint32_t *opened, uint32_t *wrong)
{
    uint32_t gone = 0;
    os_load("opened", opened, sizeof *opened);
    os_load("wrong", wrong, sizeof *wrong);
    size_t seen = os_load("gone", &gone, sizeof gone);
    *wrong += *opened % 2 ? seen != sizeof gone || gone != *opened : seen != 0;
    ++*opened;
    if (*opened % 2) {
        os_save("gone", opened, sizeof *opened);
    } else {
        os_forget("gone");
        *wrong += os_load("gone", &gone, sizeof gone) != 0;
    }
    os_save("opened", opened, sizeof *opened);
    os_save("wrong", wrong, sizeof *wrong);
}

static void open(void *app, int64_t now)
{
    moving_t *m = app;
    (void)now;
    uint16_t (*grey)(uint8_t) = (uint16_t(*)(uint8_t))(*(os_table_t **)OS_TABLE_AT)->functions[1];
    uint32_t spent[4], start = cycles();
    for (unsigned i = 0; i < 1000; i++)
        m->sum += gfx_grey((uint8_t)(i & 15));
    spent[0] = cycles() - start;
    start = cycles();
    for (unsigned i = 0; i < 1000; i++)
        m->sum += grey((uint8_t)(i & 15));
    spent[1] = cycles() - start;
    values(&spent[2], &spent[3]);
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
