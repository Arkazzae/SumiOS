/* A spirit level. Standing on an edge it shows how far that edge is from horizontal, lying down how
 * far the whole device leans. Enter makes the current position the zero, and takes that back. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sumios.h"
#include "text.h"

/* Angles are in 1/100 of a degree. */
enum {
    SAMPLE = 33000,   /* Microseconds between two readings. */
    LEVEL_BELOW = 50, /* The green screen starts below this and ends above the next, */
    LEVEL_ABOVE = 80, /* so it does not flicker at the limit. */
    LYING = 700,      /* More than this much of gravity goes through the screen, in 1/1000. */
    WAKING = 1000000, /* The sensor needs a quarter of a second. After this it has failed. */
    NOTHING = INT32_MIN,
    STARTING, /* Nor the horizon that shows until the first reading, */
    FAILED,   /* nor the dashes of a sensor that does not answer. */
};

typedef struct {
    int32_t zero[2];         /* Subtracted when standing and when lying down. */
    int32_t angle;           /* Smoothed. */
    int32_t up;              /* Where up is on the screen, clockwise from its top edge. Smoothed. */
    int32_t shown, shown_up; /* Whole degrees and direction on the screen now, or
                                 one of those from NOTHING on. */
    int64_t sampled, answered; /* When the sensor was last asked, and when it last answered. */
    bool lying, level, ready;
} level_t;

static int32_t angle_of(float y, float x)
{
    return (int32_t)lroundf(atan2f(y, x) * 5729.578f);
}

/* To -180 to 180 degrees. */
static int32_t turn(int32_t a)
{
    return a > 18000 ? a - 36000 : a < -18000 ? a + 36000 : a;
}

static void sample(level_t *l, const os_tilt_t *t)
{
    float x = t->x, y = t->y, z = t->z;
    bool lying = abs(t->z) > (l->lying ? LYING - 50 : LYING + 50);
    int32_t up = angle_of(-x, y), angle;
    if (lying) {
        angle = angle_of(sqrtf(x * x + y * y), fabsf(z));
    } else {
        /* From the nearest edge, so it works standing on any of the four. */
        angle = up % 9000;
        angle += angle > 4500 ? -9000 : angle < -4500 ? 9000 : 0;
    }
    if (l->ready && lying == l->lying) {
        angle = l->angle + (angle - l->angle) / 4;
        up = turn(l->up + turn(up - l->up) / 4);
    }
    l->angle = angle;
    l->up = up;
    l->lying = lying;
    l->ready = true;
}

/* Swaps two colours in the half of the screen towards `up`. Every pixel is one of the two or a
 * mixture, so a pixel p becomes a + b - p. */
static void swap_half(gfx_surface_t *s, int32_t up, uint16_t a, uint16_t b)
{
    float radians = (float)up / 5729.578f;
    int32_t nx = (int32_t)lroundf(sinf(radians) * 256);
    int32_t ny = (int32_t)lroundf(cosf(radians) * -256);
    uint16_t both = (uint16_t)(a + b);
    for (int y = 0; y < GFX_H; y++) {
        uint16_t *p = (uint16_t *)s->pixels + y * GFX_W;
        /* Distance of the pixel from the line through the middle, in 1/256 px, plus half a pixel.
         */
        int32_t d = (nx * (1 - GFX_W) + ny * (2 * y + 1 - GFX_H)) / 2 + 128;
        for (int x = 0; x < GFX_W; x++, d += nx) {
            if (d > 0) {
                uint16_t other = (uint16_t)(both - p[x]);
                p[x] = d >= 255 ? other : gfx_mix565(p[x], other, (uint8_t)d);
            }
        }
    }
}

static void text(gfx_surface_t *s, int y, os_font_t font, const char *line, uint16_t colour)
{
    gfx_style_t style = {os_font(font), GFX_CENTER, 0, {colour, 255}};
    gfx_text(s, GFX_W / 2, y, line, strlen(line), &style);
}

/* The horizon while the sensor starts. When it has failed, dashes stand where the degrees go. */
static void no_reading(gfx_surface_t *s, bool failed, uint16_t yellow, uint16_t night)
{
    gfx_clear(s, night);
    if (failed) {
        gfx_ink_t ink = {yellow, 255};
        for (int x = 78; x <= 111; x += 33)
            gfx_round(s, &(gfx_round_t){GFX_FX(x), GFX_FX(62), GFX_FX(26), GFX_FX(11), GFX_FX(2)},
                      ink);
        gfx_arc(s, GFX_FX(154), GFX_FX(41), GFX_FX(9.5), GFX_FX(6.5), 0, 65536, ink);
        text(s, 103, OS_FONT_17_BOLD, text_in(os_language(), TEXT_SENSOR_ERROR), yellow);
        text(s, 123, OS_FONT_14, text_in(os_language(), TEXT_SENSOR_AGAIN), yellow);
    }
    swap_half(s, 0, yellow, night);
}

static void open(void *app, int64_t now)
{
    level_t *l = app;
    os_load("zero", l->zero, sizeof l->zero);
    l->sampled = now - SAMPLE;
    l->answered = now;
    l->shown = NOTHING;
}

static void close(void *app)
{
    level_t *l = app;
    os_save("zero", l->zero, sizeof l->zero);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    level_t *l = app;
    (void)now;
    if (key->code != OS_KEY_ENTER)
        return false;
    if (key->kind == OS_PRESS && l->ready)
        l->zero[l->lying] = l->zero[l->lying] ? 0 : l->angle;
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    const uint16_t yellow = gfx_rgb(0xF2, 0xC2, 0x30), night = gfx_rgb(0x16, 0x23, 0x3A);
    const uint16_t green = gfx_rgb(0x2F, 0xD1, 0x5A), leaf = gfx_rgb(0x06, 0x2A, 0x12);
    level_t *l = app;
    if (now >= l->sampled + SAMPLE) {
        os_tilt_t tilt;
        if (!os_tilt(&tilt)) {
            int32_t shows = now >= l->answered + WAKING ? FAILED : STARTING;
            l->ready = false;
            if (l->shown != shows)
                no_reading(s, shows == FAILED, yellow, night);
            l->shown = shows;
            return now + (shows == FAILED ? 1000000 : SAMPLE);
        }
        l->answered = now;
        sample(l, &tilt);
        l->sampled = now;
    }

    int32_t angle = abs(l->angle - l->zero[l->lying]);
    l->level = angle < (l->level ? LEVEL_ABOVE : LEVEL_BELOW);
    int32_t degrees = l->level ? 0 : (angle + 50) / 100, up = l->level ? 0 : l->up;
    if (degrees == l->shown && abs(turn(up - l->shown_up)) < 10)
        return l->sampled + SAMPLE;
    l->shown = degrees;
    l->shown_up = up;

    char number[16];
    snprintf(number, sizeof number, "%d°", (int)degrees);
    gfx_number_style_t style = {GFX_FX(84), GFX_CENTER, false, {l->level ? leaf : yellow, 255}};
    gfx_clear(s, l->level ? green : night);
    gfx_number(s, GFX_FX(124), GFX_FX(97), number, &style);
    if (l->level)
        text(s, 122, OS_FONT_15_BOLD, text_in(os_language(), TEXT_LEVEL), leaf);
    else
        swap_half(s, up, yellow, night);
    return l->sampled + SAMPLE;
}

const os_app_t app_level = {SUMIOS_API, sizeof(level_t), open, close, key, draw};
