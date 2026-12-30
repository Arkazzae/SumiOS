/*
 * 2048. The tiles are drawn in code: a warm board on the left, the score
 * panel on the right. Arrows or WASD slide, Space or Enter pauses, and R
 * starts over. The best score and the game in progress stay across closing
 * the app.
 */

#include <stdio.h>
#include <string.h>

#include "2048.h"
#include "text.h"

/* Colours of the board and its tiles. */
enum {
    BACK = 0xFAF8EF,
    BOARD = 0xBBADA0,
    EMPTY = 0xCDC1B4,
    LETTERS = 0x776E65,
    LIGHT = 0xF9F6F2,
    LABEL = 0xEEE4DA,
    HINT = 0x9A8C7E,
    OVERLAY = 0x3A2E27,
    GOLD = 0xF2C14E,
    DARK_TILE = 0x3C3A32,
    MERGE_HZ = 880,
    MERGE_MS = 25,
    WIN_MS = 400,
    LOST_MS = 300,
};

static gfx_ink_t ink(uint32_t rgb)
{
    return (gfx_ink_t){
        gfx_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb),
        255,
    };
}

static uint32_t tile_colour(uint8_t exp)
{
    switch (exp) {
    case 1:
        return 0xEEE4DA;
    case 2:
        return 0xEDE0C8;
    case 3:
        return 0xF2B179;
    case 4:
        return 0xF59563;
    case 5:
        return 0xF67C5F;
    case 6:
        return 0xF65E3B;
    case 7:
        return 0xEDCF72;
    case 8:
        return 0xEDCC61;
    case 9:
        return 0xEDC850;
    case 10:
        return 0xEDC53F;
    case 11:
        return 0xEDC22E;
    default:
        return DARK_TILE;
    }
}

static uint32_t tile_letter(uint8_t exp)
{
    return exp <= 2 ? LETTERS : LIGHT;
}

static void round_rect(gfx_surface_t *s, int x, int y, int w, int h, int radius, uint32_t rgb,
                       uint8_t alpha)
{
    gfx_round_t r = {GFX_FX(x), GFX_FX(y), GFX_FX(w), GFX_FX(h), GFX_FX(radius)};
    gfx_ink_t fill = ink(rgb);

    fill.alpha = alpha;
    gfx_round(s, &r, fill);
}

/*
 * Draws `line` in the largest of `fonts` that fits `maxw`, tightening the
 * gaps if needed.
 */
static void fitted(gfx_surface_t *s, int cx, int y, const char *line, int maxw, bool bold,
                   uint32_t rgb)
{
    static const os_font_t bold_fonts[] = {
        OS_FONT_19_BOLD, OS_FONT_17_BOLD, OS_FONT_15_BOLD, OS_FONT_14_BOLD, OS_FONT_12_BOLD,
    };
    static const os_font_t plain_fonts[] = {
        OS_FONT_15,
        OS_FONT_14,
        OS_FONT_12,
    };
    const os_font_t *fonts = bold ? bold_fonts : plain_fonts;
    int n = bold ? (int)(sizeof bold_fonts / sizeof *bold_fonts)
                 : (int)(sizeof plain_fonts / sizeof *plain_fonts);
    size_t len = strlen(line);
    os_font_t font = fonts[n - 1];
    int8_t track = 0;
    int width;

    for (int i = 0; i < n; i++) {
        if (gfx_text_width(os_font(fonts[i]), line, len, 0) <= maxw) {
            font = fonts[i];
            break;
        }
    }

    width = gfx_text_width(os_font(font), line, len, 0);
    if (width > maxw && len > 1) {
        int gaps = (int)len;
        int t = -((width - maxw) * 16 + gaps - 1) / gaps;

        if (t < -128)
            t = -128;
        track = (int8_t)t;
    }

    gfx_style_t style = {os_font(font), GFX_CENTER, track, ink(rgb)};

    gfx_text(s, cx, y, line, len, &style);
}

static void small_text(gfx_surface_t *s, int cx, int y, const char *line, int maxw, uint32_t rgb,
                       bool bold)
{
    os_font_t font = bold ? OS_FONT_12_BOLD : OS_FONT_12;
    size_t len = strlen(line);
    int width = gfx_text_width(os_font(font), line, len, 0);
    int8_t track = 0;
    gfx_style_t style;

    if (width > maxw && len > 1) {
        int gaps = (int)len;
        int t = -((width - maxw) * 16 + gaps - 1) / gaps;

        if (t < -128)
            t = -128;
        track = (int8_t)t;
    }

    style = (gfx_style_t){os_font(font), GFX_CENTER, track, ink(rgb)};
    gfx_text(s, cx, y, line, len, &style);
}

static gfx_rect_t tile_rect(int i)
{
    int x = BOARD_X + BOARD_PAD + i % COLS * (TILE + GAP);
    int y = BOARD_Y + BOARD_PAD + i / COLS * (TILE + GAP);

    return (gfx_rect_t){(int16_t)x, (int16_t)y, TILE, TILE};
}

static void draw_tile(gfx_surface_t *s, gfx_rect_t r, uint8_t exp)
{
    uint32_t background = exp ? tile_colour(exp) : EMPTY;
    char value[16];
    os_font_t font;
    int8_t track = 0;
    int baseline = r.y + 20;

    round_rect(s, r.x, r.y, r.w, r.h, 3, background, 255);
    if (!exp)
        return;

    snprintf(value, sizeof value, "%u", (unsigned)(1u << exp));

    if (exp <= 3) {
        font = OS_FONT_19_BOLD;
    } else if (exp <= 6) {
        font = OS_FONT_17_BOLD;
    } else if (exp <= 9) {
        font = OS_FONT_14_BOLD;
        track = -16;
        baseline = r.y + 19;
    } else {
        font = OS_FONT_12_BOLD;
        track = -24;
        baseline = r.y + 18;
    }

    gfx_style_t style = {
        os_font(font),
        GFX_CENTER,
        track,
        ink(tile_letter(exp)),
    };

    gfx_text(s, r.x + TILE / 2, baseline, value, strlen(value), &style);
}

static void draw_stat(gfx_surface_t *s, int y, const char *label, uint32_t value)
{
    char number[16];
    int cx = PANEL_X + PANEL_W / 2;

    round_rect(s, PANEL_X, y, PANEL_W, 34, 5, BOARD, 255);
    small_text(s, cx, y + 13, label, PANEL_W - 8, LABEL, true);
    snprintf(number, sizeof number, "%u", (unsigned)value);
    fitted(s, cx, y + 29, number, PANEL_W - 10, true, LIGHT);
}

static void draw_overlay(gfx_surface_t *s, const twenty_t *a)
{
    const game_t *g = &a->game;
    const char *lang;
    const char *headline;
    const char *sub;
    bool record;
    int cx;
    uint32_t head_rgb;

    if (g->phase == PLAYING)
        return;

    round_rect(s, BOARD_X, BOARD_Y, BOARD_SIZE, BOARD_SIZE, 7, OVERLAY, 216);
    lang = os_language();

    if (g->phase == PAUSED)
        headline = text_in(lang, TEXT_PAUSED);
    else if (g->phase == WON)
        headline = text_in(lang, TEXT_WON);
    else
        headline = text_in(lang, TEXT_GAME_OVER);

    if (g->phase == PAUSED)
        sub = text_in(lang, TEXT_RESUME);
    else
        sub = text_in(lang, TEXT_AGAIN);

    record = g->phase != PAUSED && g->score > a->best_before && g->score > 0;
    cx = BOARD_X + BOARD_SIZE / 2;
    head_rgb = g->phase == WON ? GOLD : LIGHT;

    if (record) {
        fitted(s, cx, 58, headline, BOARD_SIZE - 12, true, head_rgb);
        small_text(s, cx, 77, text_in(lang, TEXT_NEW_BEST), BOARD_SIZE - 12, GOLD, true);
        fitted(s, cx, 96, sub, BOARD_SIZE - 12, false, LIGHT);
    } else {
        int head_y = g->phase == PAUSED ? 64 : 62;

        fitted(s, cx, head_y, headline, BOARD_SIZE - 12, true, head_rgb);
        fitted(s, cx, head_y + 21, sub, BOARD_SIZE - 12, false, LIGHT);
    }
}

static void draw_all(gfx_surface_t *s, const twenty_t *a)
{
    const char *lang;
    int cx = PANEL_X + PANEL_W / 2;
    gfx_number_style_t title = {
        GFX_FX(28),
        GFX_CENTER,
        false,
        ink(LETTERS),
    };

    gfx_surface_clip(s, NULL);
    gfx_clear(s, ink(BACK).value);
    round_rect(s, BOARD_X, BOARD_Y, BOARD_SIZE, BOARD_SIZE, 7, BOARD, 255);

    for (int i = 0; i < CELLS; i++)
        draw_tile(s, tile_rect(i), a->game.cell[i]);

    lang = os_language();

    gfx_number(s, GFX_FX(cx), GFX_FX(29), "2048", &title);
    draw_stat(s, 36, text_in(lang, TEXT_SCORE), a->game.score);
    draw_stat(s, 74, text_in(lang, TEXT_BEST), a->best);
    small_text(s, cx, 118, text_in(lang, TEXT_PAUSE_HINT), PANEL_W, HINT, false);
    small_text(s, cx, 130, text_in(lang, TEXT_RESTART_HINT), PANEL_W, HINT, false);

    draw_overlay(s, a);
}

/*
 * Saves the best score and the game, or that there is no game to come
 * back to.
 */
static void keep(const twenty_t *a)
{
    saved_t saved = {0};

    if (a->game.phase == PLAYING || a->game.phase == PAUSED) {
        game_save(&a->game, &saved);
        saved.best_before = a->best_before;
    }

    os_save("best", &a->best, sizeof a->best);
    os_save("game", &saved, sizeof saved);
}

static void new_game(twenty_t *a)
{
    game_new(&a->game);
    a->best_before = a->best;
}

static void open(void *app, int64_t now)
{
    twenty_t *a = app;
    uint32_t best;
    saved_t saved;

    (void)now;

    if (os_load("best", &best, sizeof best) == sizeof best && best <= MAX_SCORE)
        a->best = best;

    new_game(a);

    if (os_load("game", &saved, sizeof saved) == sizeof saved && game_load(&a->game, &saved)) {
        if (saved.best_before < a->best)
            a->best_before = saved.best_before;
        else
            a->best_before = a->best;
        if (a->game.score > a->best)
            a->best = a->game.score;
    }
}

static void close(void *app)
{
    twenty_t *a = app;

    if (a->game.phase == PLAYING)
        game_pause(&a->game);

    keep(a);
}

static int way_of(unsigned code)
{
    switch (code) {
    case OS_KEY_UP:
    case 'w':
    case 'W':
        return UP;
    case OS_KEY_RIGHT:
    case 'd':
    case 'D':
        return RIGHT;
    case OS_KEY_DOWN:
    case 's':
    case 'S':
        return DOWN;
    case OS_KEY_LEFT:
    case 'a':
    case 'A':
        return LEFT;
    }

    return -1;
}

static void play_move(twenty_t *a, int way)
{
    int events = game_move(&a->game, way);

    if (a->game.score > a->best)
        a->best = a->game.score;

    if (events & MERGED)
        os_tone(MERGE_HZ, MERGE_MS);

    if (events & REACHED)
        os_tone(1320, WIN_MS);
    else if (events & STUCK)
        os_tone(110, LOST_MS);

    if (events & (REACHED | STUCK))
        keep(a);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    twenty_t *a = app;
    game_t *g = &a->game;
    unsigned code = key->code;
    int way = way_of(code);
    bool enter = code == OS_KEY_ENTER || code == ' ';
    bool restart = code == 'r' || code == 'R';

    (void)now;

    if (way < 0 && !enter && !restart)
        return false;

    if (key->kind != OS_PRESS)
        return true;

    if (restart) {
        new_game(a);
        return true;
    }

    if (g->phase == PAUSED) {
        game_resume(g);

        if (way >= 0)
            play_move(a, way);
    } else if (g->phase == PLAYING) {
        if (way >= 0)
            play_move(a, way);
        else
            game_pause(g);
    } else if (code == OS_KEY_ENTER) {
        new_game(a);
    }

    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)now;
    draw_all(s, app);
    return OS_NEVER;
}

const os_app_t app_slide2048 = {
    SUMIOS_API, sizeof(twenty_t), open, close, key, draw,
};
