#include "ui/home.h"

#include "draw.h"
#include "parts.h"

enum {
    CARD_Y = 27,
    STEP = 105,   /* From one card to the next, which shows at the right edge. */
    PAUSED = 115, /* What a paused background keeps, in 1/256. */
    MARKED = 37,  /* How much a picture under a sign dims, in 1/64. */
};

static bool live(const ui_home_t *home)
{
    return home->card && home->live >= UI_ONE / 2;
}

static int card_x(const ui_home_t *home)
{
    return home->next || home->from ? 128 : 132;
}

/* How far the switch has come, slowing down at the end. */
static ui_frac_t eased(const ui_home_t *home)
{
    if (!home->from || home->switched >= UI_ONE)
        return UI_ONE;
    int64_t rest = UI_ONE - max(home->switched, 0);
    return (ui_frac_t)(UI_ONE - rest * rest / UI_ONE * rest / UI_ONE);
}

typedef struct {
    const ui_card_t *card;
    int x;
} place_t;

/* The pictures from back to front. Returns how many. */
static int places(const ui_home_t *home, place_t out[3])
{
    int x = card_x(home), n = 0, moved = (int)((int64_t)STEP * (UI_ONE - eased(home)) / UI_ONE);
    if (home->from && !home->back) {
        if (moved)
            out[n++] = (place_t){home->from, x};
        out[n++] = (place_t){home->card, x + moved};
        if (home->next)
            out[n++] = (place_t){home->next, x + STEP + moved};
        return n;
    }
    out[n++] = (place_t){home->card, x};
    const ui_card_t *right = home->from ? home->from : home->next;
    if (right)
        out[n++] = (place_t){right, x + STEP - moved};
    return n;
}

static void beside(gfx_surface_t *s, const ui_home_t *home)
{
    const ui_card_t *card = home->card;
    int width = card_x(home) - 24;
    place_t at[3];
    for (int i = 0, n = places(home, at); i < n; i++)
        if (at[i].card->mark && at[i].x < 200)
            gfx_icon(s, at[i].card->mark, GFX_FX(at[i].x + 48), GFX_FX(CARD_Y + 48), GFX_FX(38),
                     level(UI_FOCUS));
    if (home->controls) {
        ui_status_t status = home->status;
        status.left = home->time;
        ui_status(s, &status);
        home_controls(s, home->controls, card, width);
        return;
    }
    gfx_style_t clock = ui_style(UI_FONT_CLOCK_LIVE, UI_FOCUS, GFX_LEFT);
    gfx_style_t title = ui_style(UI_FONT_ROW_FOCUS, UI_FOCUS, GFX_LEFT);
    gfx_style_t line = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_LEFT);
    clock.track = UI_TRACK_CLOCK_LIVE;
    ui_status(s, &home->status);
    label(s, 12, 64, home->time, width, &clock);
    label(s, 12, 94, card->title, width, &title);
    label(s, 12, 110, card->line, width, &line);
    home_bar(s, 119, width, card->progress);
}

void ui_home(gfx_surface_t *s, const ui_home_t *home)
{
    if (live(home))
        beside(s, home);
    else
        home_quiet(s, home);
}

/* The colours of a card, `keep` of them in 1/256, `t` of the way from `a` to `b`. */
static void blend(const ui_card_t *a, const ui_card_t *b, ui_frac_t t, gfx_backdrop_t *out)
{
    static const gfx_backdrop_t black;
    const uint8_t *from = (const uint8_t *)(a && a->backdrop ? a->backdrop : &black);
    const uint8_t *to = (const uint8_t *)(b->backdrop ? b->backdrop : &black);
    int64_t keep_from = a && a->paused ? PAUSED : 256, keep_to = b->paused ? PAUSED : 256;
    int64_t u = UI_ONE - t;
    for (size_t i = 0; i < sizeof *out; i++)
        ((uint8_t *)out)[i] =
            (uint8_t)((from[i] * keep_from * u + to[i] * keep_to * t + 128 * UI_ONE) /
                      (256 * (int64_t)UI_ONE));
}

void ui_home_scene(const ui_home_t *home, ui_home_layers_t *layers, gfx_scene_t *scene)
{
    scene->backdrop = NULL;
    scene->pictures = layers->pictures;
    scene->picture_count = 0;
    if (!live(home))
        return;
    const ui_card_t *card = home->card;
    ui_frac_t t = eased(home);
    bool from = home->from && t < UI_ONE;
    if (from && (home->from->backdrop || card->backdrop)) {
        blend(home->from, card, t, &layers->backdrop);
        scene->backdrop = &layers->backdrop;
    } else if (card->backdrop && card->paused) {
        blend(NULL, card, UI_ONE, &layers->backdrop);
        scene->backdrop = &layers->backdrop;
    } else {
        scene->backdrop = card->backdrop;
    }
    place_t at[3];
    int n = places(home, at);
    for (int i = 0; i < n; i++)
        layers->pictures[i] = (gfx_picture_t){at[i].card->picture, (int16_t)at[i].x, CARD_Y,
                                              GFX_FX(13), at[i].card->mark ? MARKED : 0};
    scene->picture_count = (uint8_t)n;
}
