#include "../common/scene.h"
#include "radio.h"

enum { MIDDLE = 120, ROW = 50, LEFT = MIDDLE - BIG / 2, TOP = ROW - BIG / 2 };
enum { ORANGE = 0xe08a3c, CREAM = 0xfff0d6, BROWN = 0x5b2f12, SAND = 0xe3c39a };

static void device(gfx_surface_t *s)
{
    line(s, 142, 37, 151, 19, 2.5, CREAM);
    circle(s, 151, 19, 3, CREAM);
    box(s, 91, 36, 58, 41, 7, CREAM);
    circle(s, 108, 57, 13, BROWN);
    ring(s, 108, 57, 9, 1.5, ORANGE);
    ring(s, 108, 57, 4.5, 1.5, ORANGE);
    box(s, 125, 43, 19, 12, 2, BROWN);
    box(s, 136, 44, 2, 10, 0, ORANGE);
    circle(s, 129.5, 66, 4.5, BROWN);
    circle(s, 140, 66, 4.5, BROWN);
}

static void torn_list(gfx_surface_t *s)
{
    static const uint8_t sheet[][2] = {{97, 20},  {132, 20}, {143, 31}, {143, 66}, {135, 72},
                                       {128, 65}, {120, 74}, {112, 66}, {104, 73}, {97, 67}};
    enum { POINTS = sizeof sheet / sizeof *sheet };
    gfx_point_t p[POINTS];
    for (int i = 0; i < POINTS; i++)
        p[i] = (gfx_point_t){FX(sheet[i][0]), FX(sheet[i][1])};
    gfx_polygon(s, p, POINTS, ink(CREAM));
    tri(s, 132, 20, 143, 31, 132, 31, SAND);
    for (int i = 0; i < 3; i++) {
        int y = 37 + 10 * i;
        tri(s, 103, y - 3.5, 109, y, 103, y + 3.5, ORANGE);
        box(s, 113, y - 2, (int[]){23, 17, 21}[i], 4, 1.5, BROWN);
    }
}

void radio_nothing(gfx_surface_t *s, bool unreadable)
{
    static const struct {
        uint8_t from, size, alpha;
    } places[] = {{74, MID, 26}, {74 + 53, SMALL, 16}};
    for (int i = 0; i < 2; i++)
        for (int side = -1; side <= 1; side += 2) {
            int z = places[i].size;
            faint(s, MIDDLE + side * places[i].from - z / 2, ROW - z / 2, z, z, z * .14, WHITE,
                  places[i].alpha);
        }
    box(s, LEFT, TOP, BIG, BIG, BIG * .14, unreadable ? 0x8a4a1c : ORANGE);
    if (unreadable)
        torn_list(s);
    else
        device(s);
}
