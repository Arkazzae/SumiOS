#include "ui/home.h"

#include "draw.h"
#include "wordmark.h"

enum { CARD_Y = 27, CARD_SIZE = 96, PEEK_GAP = 9 };

static bool live(const ui_home_t *home)
{
    return home->card && home->live >= UI_ONE / 2;
}

static int card_x(const ui_home_t *home)
{
    return home->next ? 124 : 132;
}

static void quiet(gfx_surface_t *s, const ui_home_t *home)
{
    ui_status_t status = home->status;
    status.left = NULL;
    ui_status(s, &status);
    int y = home->notice ? -8 : 0;
    gfx_style_t date = ui_style(UI_FONT_VALUE_STRONG, UI_STATUS, GFX_CENTER);
    gfx_style_t clock = ui_style(UI_FONT_CLOCK, UI_FOCUS, GFX_CENTER);
    gfx_style_t notice = ui_style(UI_FONT_VALUE_STRONG, UI_FOCUS, GFX_CENTER);
    clock.track = UI_TRACK_CLOCK;
    label(s, 120, 44 + y, home->date, 216, &date);
    if (home->time)
        label(s, 120, 97 + y, home->time, 240, &clock);
    else
        wordmark(s);
    label(s, 120, 116, home->notice, 216, &notice);
}

static void beside(gfx_surface_t *s, const ui_home_t *home)
{
    const ui_card_t *card = home->card;
    int width = card_x(home) - 24;
    gfx_style_t clock = ui_style(UI_FONT_CLOCK_LIVE, UI_FOCUS, GFX_LEFT);
    gfx_style_t title = ui_style(UI_FONT_ROW_FOCUS, UI_FOCUS, GFX_LEFT);
    gfx_style_t line = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_LEFT);
    clock.track = UI_TRACK_CLOCK_LIVE;
    ui_status(s, &home->status);
    label(s, 10, 64, home->time, width + 2, &clock);
    label(s, 12, 94, card->title, width, &title);
    label(s, 12, 110, card->line, width, &line);
    if (card->progress < 0)
        return;
    gfx_fx_t done = (gfx_fx_t)((int64_t)GFX_FX(width) * min(card->progress, UI_ONE) >> 16);
    box(s, GFX_FX(12), GFX_FX(119), GFX_FX(width), GFX_FX(3), GFX_FX(1.5), UI_BAR_EMPTY);
    box(s, GFX_FX(12), GFX_FX(119), max(done, GFX_FX(3)), GFX_FX(3), GFX_FX(1.5), UI_FOCUS);
}

void ui_home(gfx_surface_t *s, const ui_home_t *home)
{
    if (live(home))
        beside(s, home);
    else
        quiet(s, home);
}

void ui_home_scene(const ui_home_t *home, gfx_picture_t *pictures, gfx_scene_t *scene)
{
    scene->backdrop = NULL;
    scene->pictures = pictures;
    scene->picture_count = 0;
    if (!live(home))
        return;
    int x = card_x(home);
    scene->backdrop = home->card->backdrop;
    pictures[0] = (gfx_picture_t){home->card->picture, (int16_t)x, CARD_Y, GFX_FX(13)};
    scene->picture_count = 1;
    if (home->next) {
        x += CARD_SIZE + PEEK_GAP;
        pictures[1] = (gfx_picture_t){home->next->picture, (int16_t)x, CARD_Y, GFX_FX(13)};
        scene->picture_count = 2;
    }
}
