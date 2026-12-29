#include "../common/ui.h"

enum { BG = 0x102c2c, MINT = 0x8bf7b0, PALE = 0xaccbc7, GOAL = 5000 };
enum { WAKING = 1000000 }; /* The sensor needs a quarter of a second. After this it has failed. */
typedef struct {
    os_steps_t walk;
    int64_t answered; /* When the sensor last answered, or had no reason to. */
    bool asking;
} counter_t;

static void start(void *app, int64_t now)
{
    counter_t *a = app;
    os_steps(OS_STEPS_READ, &a->walk);
    a->answered = now;
}

static void finish(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    counter_t *a = app;
    if (k->kind != OS_PRESS)
        return true;
    if (a->asking) {
        if (k->code == OS_KEY_ENTER)
            os_steps(OS_STEPS_RESET, &a->walk);
        else if (k->code != OS_KEY_ESC)
            return true;
        a->asking = false;
    } else if (lower(k->code) == 'r')
        a->asking = true;
    else if (lower(k->code) == 'b')
        os_steps(OS_STEPS_BACKGROUND, &a->walk);
    else if (k->code == ' ' || k->code == OS_KEY_ENTER) {
        os_steps(OS_STEPS_PAUSE, &a->walk);
        a->answered = now;
    } else
        return false;
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    counter_t *a = app;
    os_steps(OS_STEPS_READ, &a->walk);
    if (a->walk.sensor || a->walk.paused)
        a->answered = now;
    clear(s, BG);
    unsigned n = a->walk.count;
    unsigned meters = n * 75 / 100;
    char buf[40];
    ring(s, 59, 48, 35, 9, 0x23504b);
    if (n)
        gfx_arc(s, FX(59), FX(48), FX(35), FX(9), 0, n >= GOAL ? 65536 : (int)(n * 65536 / GOAL),
                ink(MINT));
    snprintf(buf, sizeof buf, "%u%%", n >= GOAL ? 100 : n * 100 / GOAL);
    C(59, 54, buf, Title, MINT);
    C(59, 105, a->walk.background ? T(ON) : T(OFF), CaptionB, a->walk.background ? MINT : PALE);
    L(118, 26, a->walk.paused ? T(PAUSE) : T(STEPS), SmallB, PALE);
    snprintf(buf, sizeof buf, "%u", n);
    gfx_number_style_t st = {FX(n > 9999 ? 26 : 38), GFX_LEFT, false, ink(WHITE)};
    gfx_number(s, FX(116), FX(65), buf, &st);
    if (meters < 1000)
        snprintf(buf, sizeof buf, "~%u m", meters);
    else
        snprintf(buf, sizeof buf, "~%u.%02u km", meters / 1000, (meters / 10) % 100);
    L(118, 86, buf, SmallB, MINT);
    if (n < GOAL) {
        snprintf(buf, sizeof buf, "%s %u", T(REMAINING), GOAL - n);
        L(118, 104, buf, Caption, PALE);
    } else {
        L(118, 104, T(REACHED), CaptionB, MINT);
    }
    C(120, 126,
      a->asking                     ? T(RESET)
      : a->walk.unsaved             ? T(SAVE)
      : a->walk.paused              ? T(RESUME)
      : now >= a->answered + WAKING ? T(SENSOR)
                                    : T(HINT),
      CaptionB, a->asking ? 0xffbe88 : PALE);
    return now + (a->walk.paused ? 1000000 : 200000);
}
const os_app_t app_pedometer = {SUMIOS_API, sizeof(counter_t), start, finish, key, draw};
