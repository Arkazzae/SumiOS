/* The shelf without books and the contents without chapters. */
#include "scene.h"
#include "../common/scene_side.h"

enum {
    PAPER = 0x141210,
    INK = 0xefe4d4,
    DIM = 0xa89b8a,
    TRACK = 0x44403b,
    BROWN = 0x6e4a2f, /* Of a book without a cover. */
    BEHIND = 0x4a3527,
    RIBBON = 0x8c2f28,
};

void shelf_scene(gfx_surface_t *s, shelf_scene_t what)
{
    clear(s, PAPER);
    text_t title = TEXT_NO_BOOKS, hint = TEXT_PUT_BOOKS;
    if (what == SHELF_BARE) {
        box(s, 40, 33, 50, 71, 3, BEHIND);
        box(s, 12, 8, 68, 96, 4, BROWN);
        faint(s, 19, 8, 1.5, 96, 0, PAPER, 90);
        fill(s, 56, 8, 13, 34, INK);
        tri(s, 56, 42, 69, 42, 62.5, 35, BROWN);
    } else if (what == SHELF_NO_CARD) {
        sd_card(s, 12, 8, 96, DIM, PAPER);
        title = TEXT_NO_CARD;
        hint = TEXT_PUT_CARD;
    } else {
        /* Books to the edges of the card. */
        static const struct {
            uint8_t x, w, h;
            unsigned c;
        } books[] = {{18, 11, 46, RIBBON},
                     {30, 8, 52, 0x2f5d50},
                     {39, 13, 42, 0x7a5c1e},
                     {53, 9, 38, 0x34506e},
                     {63, 13, 34, 0x5b3a66}};
        sd_card(s, 12, 8, 96, DIM, PAPER);
        for (size_t i = 0; i < sizeof books / sizeof *books; i++)
            box(s, books[i].x, 99 - books[i].h, books[i].w, books[i].h, 1.5, books[i].c);
        title = TEXT_CARD_FULL;
        hint = TEXT_FREE_SPACE;
    }
    beside(s, 102, 42, 126, text_in(os_language(), title), text_in(os_language(), hint), INK, DIM);
}

void contents_scene(gfx_surface_t *s)
{
    /* The page where the list would be. */
    box(s, 156, 42, 72, 110, 4, INK);
    box(s, 166, 54, 30, 5, 2, DIM);
    for (int i = 0; i < 5; i++) {
        box(s, 166, 72 + 13 * i, i == 2 ? 34 : 52, 3, 1.5, 0xb5a894);
    }
    beside(s, 12, 62, 134, T(NO_CONTENTS), T(CONTENTS_BACK), INK, DIM);
}
