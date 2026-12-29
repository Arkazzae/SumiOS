/* What the console emulators show around a game: the empty places of the list, and one large
 * cartridge while a game loads, saves or refuses to start. An app defines cartridge(), its small
 * drawing for a row, and big_cartridge(). */
#pragma once
#include "beside.h"

enum { CART_X = 160, CART_Y = 24, CART_ROOM = 140, PLACE = 0x3a3a3a, HINT = 0xbbbbbb };
/* What is known about the card. A look at it again, every other second, keeps the last answer. */
typedef enum { UNSEEN, NO_GAMES, CARDLESS, UNREADABLE } seen_t;

static void cartridge(gfx_surface_t *s, int x, int y, unsigned col, unsigned bg);
static void big_cartridge(gfx_surface_t *s, int y, const char *name, bool file);

static inline seen_t seen(const char *error)
{
    return !error ? NO_GAMES : error == T(NO_CARD) ? CARDLESS : UNREADABLE;
}

/* The name of the game on its label, without the extension. */
static inline void cart_name(gfx_surface_t *s, int x, int y, int room, int rows, const char *name,
                             bool file, unsigned col)
{
    char text[OS_NAME_MAX + 1];
    copy_text(text, sizeof text, name);
    char *dot = strrchr(text, '.');
    if (file && dot)
        *dot = 0;
    wrapped(s, x, y, text, CaptionB, col, room, rows, 13);
}

/* A crack from the right edge of the cartridge to its middle. */
static inline void cart_crack(gfx_surface_t *s, int y)
{
    static const int8_t at[][2] = {{75, 0}, {62, 5}, {66, 11}, {51, 13}, {55, 20}, {40, 23}};
    gfx_point_t p[6];
    for (int i = 0; i < 6; i++)
        p[i] = (gfx_point_t){FX(CART_X + at[i][0]), FX(y + at[i][1])};
    gfx_polyline(s, p, 6, FX(3), ink(0));
}

/* The two rows under the built-in game, waiting for others. `quiet`: too early for words. */
static inline void empty_places(gfx_surface_t *s, seen_t card, bool quiet, unsigned accent,
                                unsigned faded)
{
    for (int y = 66; y <= 101; y += 35) {
        box(s, 8, y, 224, 30, 9, PLACE);
        box(s, 9, y + 1, 222, 28, 8, 0);
        if (y == 66 && card >= CARDLESS)
            sd_card(s, 17, y + 6, 18, accent, 0);
        else
            cartridge(s, 16, y + 6, faded, 0);
    }
    if (card == UNSEEN) {
        if (!quiet)
            L(40, 86, T(READING), Row, HINT);
        return;
    }
    const char *title = card == NO_GAMES ? T(EMPTY) : card == CARDLESS ? T(NO_CARD) : T(CARD_ERROR);
    const char *hint = card == NO_GAMES ? T(PUT_GAMES) : card == CARDLESS ? T(INSERT) : T(REINSERT);
    fit(40, 86, title, RowB, WHITE, 98);
    R(222, 85, T(REFRESH), CaptionB, accent);
    fit(40, 121, hint, Small, HINT, 186);
}

/* While a game loads or is saved. The words come only when it takes long. */
static inline void cart_waits(gfx_surface_t *s, const char *name, bool file, const char *words)
{
    clear(s, 0);
    big_cartridge(s, CART_Y, name, file);
    if (words)
        beside(s, 67, CART_ROOM, words, NULL, WHITE, HINT);
}

/* A game that does not start. `why` is a line of its own, or NULL. */
static inline void cart_refused(gfx_surface_t *s, const char *name, bool file, const char *error,
                                const char *why, unsigned accent)
{
    clear(s, 0);
    if (error == T(READ_FAILED))
        sd_card(s, 168, 29, 76, accent, 0);
    else {
        big_cartridge(s, CART_Y, name, file);
        if (error == T(BAD_ROM))
            cart_crack(s, CART_Y + 50);
    }
    if (why) {
        int y = beside(s, 57, CART_ROOM, error, why, WHITE, accent);
        L(12, y + 22, T(BACK), Small, HINT);
    } else
        beside(s, 67, CART_ROOM, error, T(BACK), WHITE, HINT);
}

/* Above the two answers to a save that failed. The lower half is behind the first of them. */
static inline void cart_unsaved(gfx_surface_t *s, const char *name, bool file, const char *error)
{
    gfx_surface_clip(s, &(gfx_rect_t){0, 0, GFX_W, 80});
    big_cartridge(s, 8, name, file);
    gfx_surface_clip(s, NULL);
    beside(s, 33, CART_ROOM, error, NULL, WHITE, HINT);
}
