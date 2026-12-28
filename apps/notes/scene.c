/* What the list shows while there is no note in it. */
#include "scene.h"
#include "../common/scene_side.h"

enum { YELLOW = 0xffd60a, BLACK = 0, SOFT = 0x4c4003 };

void notes_scene(gfx_surface_t *s, notes_scene_t what)
{
    static const text_t words[][2] = {
        [NOTES_NONE] = {TEXT_NONE, TEXT_START},
        [NOTES_NO_CARD] = {TEXT_NO_CARD, TEXT_PUT_CARD},
        [NOTES_UNREADABLE] = {TEXT_UNREADABLE, TEXT_AGAIN},
    };
    if (what == NOTES_NO_CARD)
        sd_card(s, 169, 42, 74, BLACK, YELLOW);
    else if (what == NOTES_UNREADABLE)
        cracked_card(s, 169, 42, 74, BLACK, YELLOW, YELLOW);
    else {
        /* A sheet with a turned corner, longer than the screen. */
        static const double sheet[][2] = {{155, 45}, {205, 45}, {223, 63}, {223, 150}, {155, 150}};
        soft_shape(s, sheet, 5, 8, BLACK);
        fill(s, 203, 40, 26, 26, YELLOW);
        tri(s, 206, 43, 206, 63, 226, 63, BLACK);
        for (int i = 0; i < 4; i++)
            fill(s, 161, 76 + 15 * i, 56, 2, 0xbfa008);
        line(s, 171, 51, 171, 135, 2, 0xbfa008);
    }
    beside(s, 12, 60, 132, text_in(os_language(), words[what][0]),
           text_in(os_language(), words[what][1]), BLACK, SOFT);
}
