/* A steady field of light. Only a key or the end of the hints needs a draw. */
#include "../common/ui.h"
#include "light.h"

enum { HINT_US = 2000000 };
typedef struct {
    torch_light_t light;
    uint8_t colour, level;
    bool off;
    int64_t until;
} torch_t;

static void open_app(void *app, int64_t now)
{
    torch_t *a = app;
    a->light = (torch_light_t){TORCH_V1, TORCH_MAX};
    a->level = TORCH_MAX;
    a->until = now + HINT_US;
}

static void close_app(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    torch_t *a = app;
    if (k->code == OS_KEY_ESC)
        return false;
    if (k->kind == OS_RELEASE)
        return true;
    if (k->kind == OS_PRESS && k->code == OS_KEY_ENTER)
        a->off = !a->off;
    else if (!a->off) {
        if (k->code == OS_KEY_UP && a->level < TORCH_MAX)
            ++a->level;
        if (k->code == OS_KEY_DOWN && a->level > 1)
            --a->level;
        if (k->kind == OS_PRESS && k->code == OS_KEY_LEFT)
            a->colour = (a->colour + 2) % 3;
        if (k->kind == OS_PRESS && k->code == OS_KEY_RIGHT)
            a->colour = (a->colour + 1) % 3;
    }
    a->until = now + HINT_US;
    return true;
}

static unsigned dim(unsigned c, unsigned level)
{
    return ((c >> 16) * level / TORCH_MAX << 16) |
           (((c >> 8) & 255) * level / TORCH_MAX << 8) |
           ((c & 255) * level / TORCH_MAX);
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    static const unsigned field[] = {WHITE, 0xffd18a, 0xff0000};
    static const unsigned primary[] = {0x282828, 0x402107, 0x240000};
    static const unsigned sub[] = {0x525252, 0x61421c, 0x430000};
    static const unsigned empty[] = {0xd9d9d9, 0xd9a963, 0xb90000};
    static const text_t names[] = {TEXT_WHITE, TEXT_WARM, TEXT_RED};
    torch_t *a = app;
    bool hints = now < a->until;
    a->light.level = a->off ? hints : a->level;
    if (a->off) {
        clear(s, 0);
        if (hints) {
            C(120, 62, "Enter", RowB, 0x959595);
            C(120, 82, T(ON), Small, 0x777777);
        }
    } else {
        unsigned i = a->colour;
        bool pwm = a->light.version == TORCH_PWM;
        clear(s, pwm ? field[i] : dim(field[i], a->level));
        if (hints) {
            unsigned fg = primary[i], hint = sub[i], rest = empty[i];
            if (!pwm && a->level < 6) {
                fg = WHITE;
                hint = 0xeeeeee;
                rest = 0x777777;
            }
            char percent[8];
            snprintf(percent, sizeof percent, "%u%%", a->level * 10u);
            L(12, 23, text_in(os_language(), names[i]), Medium, fg);
            R(228, 23, percent, Medium, fg);
            for (int j = 0; j < TORCH_MAX; j++)
                box(s, 12 + 22 * j, 32, 18, 6, 2, j < a->level ? fg : rest);
            C(43, 101, "←→", RowB, fg);
            C(43, 121, T(COLOUR), Small, hint);
            C(120, 101, "↑↓", RowB, fg);
            C(120, 121, T(LIGHT), Small, hint);
            C(197, 101, "Enter", RowB, fg);
            C(197, 121, T(OFF), Small, hint);
        }
    }
    return hints ? a->until : OS_NEVER;
}

const os_app_t app_torch = {SUMIOS_API, sizeof(torch_t), open_app, close_app, key, draw};
