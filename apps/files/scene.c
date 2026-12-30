/* What the list shows while there is nothing in it: a folder without anything, or the card. And a
 * picture that is not on the screen yet, or never will be. */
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
    AMBER = 0xf59e0b, /* Of the pictures in the list. */
    SKY = 0xfde9c4,
    GREY_SKY = 0xd9dbe0,
};

static void folder(gfx_surface_t *s, unsigned front, unsigned inside)
{
    static const double back[][2] = {{150, 50}, {172, 50},  {179, 57},
                                     {212, 57}, {212, 102}, {150, 102}};
    static const double flap[][2] = {{163, 71}, {224, 71}, {212, 102}, {150, 102}};
    soft_shape(s, back, 6, 8, inside);
    soft_shape(s, flap, 4, 8, front);
}

/* A print with hills and a sun. */
static void print(gfx_surface_t *s, unsigned land, unsigned sky)
{
    static const double sheet[][2] = {{152, 50}, {222, 50}, {222, 102}, {152, 102}};
    static const double hills[][2] = {{156, 98}, {174, 72}, {187, 87}, {199, 76}, {218, 98}};
    soft_shape(s, sheet, 4, 8, land);
    box(s, 153, 51, 68, 50, 3, sky);
    soft_shape(s, hills, 5, 2, land);
    box(s, 200, 57, 12, 12, 6, land);
}

void files_scene(gfx_surface_t *s, files_scene_t what, bool strip)
{
    static const text_t words[][2] = {
        [FILES_FOLDER_EMPTY] = {TEXT_FOLDER_EMPTY, TEXT_MENU},
        [FILES_CARD_EMPTY] = {TEXT_CARD_EMPTY, TEXT_MENU},
        [FILES_NO_CARD] = {TEXT_NO_CARD, TEXT_PUT_CARD},
        [FILES_FOLDER_BAD] = {TEXT_UNREADABLE, TEXT_BACK},
        [FILES_CARD_BAD] = {TEXT_CARD_BAD, TEXT_AGAIN},
        [FILES_PICTURE_WAITS] = {TEXT_OPENING, TEXT_BACK},
        [FILES_PICTURE_BAD] = {TEXT_PICTURE_BAD, TEXT_BACK},
        [FILES_PICTURE_LARGE] = {TEXT_PICTURE_LARGE, TEXT_NO_MEMORY},
        [FILES_PICTURE_FOREIGN] = {TEXT_PICTURE_FOREIGN, TEXT_PICTURE_KINDS},
    };
    if (what == FILES_NO_CARD)
        sd_card(s, 169, 42, 68, BLUE, PALE);
    else if (what == FILES_CARD_BAD)
        cracked_card(s, 169, 42, 68, GREY, GROUND, GROUND);
    else if (what == FILES_FOLDER_BAD) {
        folder(s, GREY, 0x6b6f7a);
        crack(s, 146, 40, 80, 70, GROUND);
    } else if (what >= FILES_PICTURE_WAITS) {
        bool there = what == FILES_PICTURE_WAITS;
        print(s, there ? AMBER : GREY, there ? SKY : GREY_SKY);
        if (what == FILES_PICTURE_BAD)
            crack(s, 148, 42, 78, 68, GROUND);
    } else
        folder(s, ORANGE, INSIDE);
    /* Four lines of text end above the strip. */
    beside(s, 12, strip ? 50 : 58, 126, text_in(os_language(), words[what][0]),
           text_in(os_language(), words[what][1]), TEXT_INK, SOFT);
}
