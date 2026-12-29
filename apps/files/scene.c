/* What the list shows while there is nothing in it: a folder without anything, or the card. */
#include "scene.h"
#include "../common/scene_side.h"

enum {
    GROUND = 0xf7f7f7,
    TEXT_INK = 0x111114,
    SOFT = 0x6b6b73,
    BLUE = 0x0b5fe0,
    PALE = 0xdce8ff,
    ORANGE = 0xf2a531, /* Of the folders in the list. */
    INSIDE = 0xc77f14,
    GREY = 0x8b8f99,
};

static void folder(gfx_surface_t *s, unsigned front, unsigned inside)
{
    static const double back[][2] = {{150, 50}, {172, 50},  {179, 57},
                                     {212, 57}, {212, 102}, {150, 102}};
    static const double flap[][2] = {{163, 71}, {224, 71}, {212, 102}, {150, 102}};
    soft_shape(s, back, 6, 8, inside);
    soft_shape(s, flap, 4, 8, front);
}

void files_scene(gfx_surface_t *s, files_scene_t what, bool strip)
{
    static const text_t words[][2] = {
        [FILES_FOLDER_EMPTY] = {TEXT_FOLDER_EMPTY, TEXT_MENU},
        [FILES_CARD_EMPTY] = {TEXT_CARD_EMPTY, TEXT_MENU},
        [FILES_NO_CARD] = {TEXT_NO_CARD, TEXT_PUT_CARD},
        [FILES_FOLDER_BAD] = {TEXT_UNREADABLE, TEXT_BACK},
        [FILES_CARD_BAD] = {TEXT_CARD_BAD, TEXT_AGAIN},
    };
    if (what == FILES_NO_CARD)
        sd_card(s, 169, 42, 68, BLUE, PALE);
    else if (what == FILES_CARD_BAD)
        cracked_card(s, 169, 42, 68, GREY, GROUND, GROUND);
    else if (what == FILES_FOLDER_BAD) {
        folder(s, GREY, 0x6b6f7a);
        crack(s, 146, 40, 80, 70, GROUND);
    } else
        folder(s, ORANGE, INSIDE);
    /* Four lines of text end above the strip. */
    beside(s, 12, strip ? 50 : 58, 126, text_in(os_language(), words[what][0]),
           text_in(os_language(), words[what][1]), TEXT_INK, SOFT);
}
