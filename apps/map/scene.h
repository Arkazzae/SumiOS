/* A piece of a map in the colours of paint.h, for the screens that have none to show. */
#pragma once

typedef enum { PINNED, UNPINNED, PATCHY } piece_t; /* PATCHY: some of its tiles did not come. */

static void way(gfx_surface_t *s, const uint8_t (*at)[2], int n, double w, unsigned c)
{
    gfx_point_t p[8];
    for (int i = 0; i < n; i++)
        p[i] = (gfx_point_t){FX(at[i][0]), FX(at[i][1])};
    gfx_polyline(s, p, n, FX(w), ink(c));
}

static void map_piece(gfx_surface_t *s, piece_t piece)
{
    static const uint8_t river[][2] = {{180, 24}, {186, 46}, {206, 60}, {216, 84}, {213, 120}};
    static const uint8_t streets[][2][2] = {
        {{150, 53}, {240, 41}},  {{165, 32}, {171, 112}}, {{150, 95}, {172, 92}},
        {{232, 32}, {227, 112}}, {{197, 112}, {240, 95}}, {{198, 72}, {190, 112}},
    };
    static const uint8_t road[][2] = {{150, 74}, {186, 72}, {222, 69}, {240, 71}};
    gfx_surface_clip(s, &(gfx_rect_t){150, 32, 90, 80});
    box(s, 150, 32, 110, 80, 8, 0xeeeae2);
    box(s, 175, 78, 26, 27, 5, 0x9bd3a9);
    box(s, 205, 34, 24, 8, 2, 0x9bd3a9);
    fill(s, 154, 60, 7, 9, 0xd4cabe);
    fill(s, 174, 57, 11, 9, 0xd4cabe);
    fill(s, 156, 81, 9, 7, 0xd4cabe);
    fill(s, 234, 50, 6, 13, 0xd4cabe);
    fill(s, 220, 55, 6, 8, 0xd4cabe);
    way(s, river, 5, 12, 0x74c1ed);
    for (int i = 0; i < 6; i++)
        way(s, streets[i], 2, 5, 0xc3bfb9);
    for (int i = 0; i < 6; i++)
        way(s, streets[i], 2, 4, WHITE);
    way(s, road, 4, 6, 0xffc15d);
    if (piece == PATCHY) {
        static const uint8_t missing[][2] = {{196, 32}, {150, 73}};
        for (int i = 0; i < 2; i++) {
            fill(s, missing[i][0], missing[i][1], 46, 40, NIGHT);
            box(s, missing[i][0] + 1, missing[i][1] + 1, 43, 38, 4, 0x34425f);
            box(s, missing[i][0] + 2, missing[i][1] + 2, 41, 36, 3, NIGHT);
        }
        fill(s, 194, 32, 2, 80, NIGHT);
        fill(s, 150, 71, 90, 2, NIGHT);
    }
    gfx_surface_clip(s, NULL);
    if (piece != PINNED)
        return;
    circle(s, 199, 50, 12, WHITE);
    tri(s, 188, 55, 210, 55, 199, 74, WHITE);
    circle(s, 199, 50, 10, 0xe34958);
    tri(s, 190, 54.5, 208, 54.5, 199, 70, 0xe34958);
    circle(s, 199, 50, 4, WHITE);
}

static void city(gfx_surface_t *s, bool broken)
{
    map_piece(s, broken ? PATCHY : PINNED);
}
