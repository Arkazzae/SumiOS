/* The gallery without drawings: its places, and what fills the large one instead. */
#include "scene.h"
#include "../common/scene_side.h"

enum { NIGHT = 0x17171a, TILE = 0x34343b, PLACE = 0x232328 };

static void stroke(gfx_surface_t *s, const uint8_t (*at)[2], int n, unsigned c)
{
    gfx_point_t p[12];
    for (int i = 0; i < n; i++)
        p[i] = (gfx_point_t){FX(at[i][0]), FX(at[i][1])};
    gfx_polyline(s, p, n, FX(4), ink(c));
}

void gallery_scene(gfx_surface_t *s, gallery_scene_t what)
{
    for (int i = 0; i < 4; i++)
        box(s, 132 + i % 2 * 50, 36 + i / 2 * 33, 46, 26, 6, PLACE);
    if (what != GALLERY_BARE) {
        box(s, 8, 34, 116, 64, 9, TILE);
        if (what == GALLERY_NO_CARD)
            sd_card(s, 47, 40, 52, WHITE, TILE);
        else
            cracked_card(s, 47, 40, 52, WHITE, TILE, TILE);
        return;
    }
    static const uint8_t hill[][2] = {{18, 86}, {30, 80}, {44, 77},  {58, 79},
                                      {72, 84}, {86, 86}, {100, 83}, {113, 78}};
    static const uint8_t roof[][2] = {{28, 60}, {42, 46}, {56, 58}};
    static const uint8_t wall[][2] = {{32, 61}, {32, 74}};
    box(s, 8, 34, 116, 64, 9, WHITE);
    ring(s, 108, 58, 5, 4, 0xffd21f);
    stroke(s, hill, 8, 0x35b24a);
    stroke(s, wall, 2, 0xff8a1f);
    stroke(s, roof, 3, 0xe5352b);
    /* The pencil that has just drawn the roof. */
    static const gfx_point_t side[] = {
        {FX(65), FX(47)}, {FX(97), FX(35.5)}, {FX(100), FX(44)}, {FX(68), FX(55.5)}};
    tri(s, 57, 57, 65, 47, 68, 55.5, 0xf0c79a);
    tri(s, 57, 57, 60.6, 52.5, 62, 56.3, 0xe5352b);
    gfx_polygon(s, side, 4, ink(0xe5352b));
    line(s, 67.5, 51, 97.5, 40.2, 2.6, 0xff8a7f);
}
