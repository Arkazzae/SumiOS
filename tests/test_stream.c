#include <string.h>

#include "gfx/color.h"
#include "gfx/span.h"
#include "gfx/stream.h"
#include "test.h"

enum { COLUMN = GFX_ROWS };
static _Alignas(16) uint16_t app_pixels[GFX_W * GFX_ROWS];
static _Alignas(16) uint8_t indexed[GFX_W * GFX_ROWS], white[GFX_STRIDE_WHITE4(GFX_W) * GFX_ROWS];
static uint16_t palette[256], cover_pixels[96 * 96];
static _Alignas(16) uint16_t frame[GFX_W * COLUMN];

static const gfx_app_layer_t plain = {.rgb565 = app_pixels},
                             mono = {.indexed = white},
                             small = {.indexed = indexed, .palette = palette};

static void stream_frame(const gfx_scene_t *s)
{
    for (int x = 0; x < GFX_W; x += 16)
        gfx_stream(s, x, 16, frame + x * COLUMN);
}

static unsigned level_at(int x, int y)
{
    return white[y * GFX_STRIDE_WHITE4(GFX_W) + x / 2] >> (x & 1) * 4 & 15;
}

static void fill(void)
{
    srand(7);
    /* Every fourth pixel of the app is black, as white over black takes a path of its own. */
    for (int i = 0; i < GFX_W * GFX_ROWS; i++) {
        app_pixels[i] = rand() % 4 ? (uint16_t)rand() : 0;
        indexed[i] = (uint8_t)rand();
    }
    for (int i = 0; i < 256; i++)
        palette[i] = (uint16_t)rand();
    for (int i = 0; i < 96 * 96; i++)
        cover_pixels[i] = (uint16_t)rand();
    for (size_t i = 0; i < sizeof white; i++)
        white[i] = rand() % 3 ? 0 : (uint8_t)rand();
}

static unsigned cover_at(const gfx_round_t *r, int x, int y)
{
    gfx_span_t s;
    gfx_round_t turned = {r->y, r->x, r->h, r->w, r->radius};
    gfx_round_span(&turned, x, &s);
    if (y < s.x0 || y >= s.x1)
        return 0;
    return y < s.solid0 ? s.left[y - s.x0] : y < s.solid1 ? s.fill : s.right[y - s.solid1];
}

static uint16_t picture_over(uint16_t p, const gfx_picture_t *i, int x, int y)
{
    int u = x - i->x, v = y - i->y;
    if (u < 0 || v < 0 || u >= i->image.w || v >= i->image.h)
        return p;
    gfx_round_t r = {i->x * 256, i->y * 256, i->image.w * 256, i->image.h * 256, i->radius};
    uint16_t c = gfx_scale565(i->image.pixels[v * i->image.stride + u], 64u - i->dim);
    return gfx_mix565(p, c, (uint8_t)cover_at(&r, x, y));
}

/* A cover of noise with every colour, and a shade from light at the top left to dark. */
static _Alignas(4) uint8_t cover_bytes[GFX_W / 2 * GFX_H], shade_rows[GFX_H], shade_floor[GFX_H],
    shade_columns[GFX_W];
static uint16_t cover_palette[16];
static gfx_cover_t cover = {cover_bytes, cover_palette, shade_rows,
                            shade_floor, shade_columns, 100};

static void fill_cover(void)
{
    for (size_t i = 0; i < sizeof cover_bytes; i++)
        cover_bytes[i] = (uint8_t)rand();
    for (int i = 0; i < 16; i++)
        cover_palette[i] = (uint16_t)(i ? rand() : 0xffff);
    for (int y = 0; y < GFX_H; y++) {
        shade_rows[y] = (uint8_t)(y * 255 / (GFX_H - 1));
        shade_floor[y] = (uint8_t)(y > 90 ? (y - 90) * 5 : y < 10 ? 100 - y * 10 : 0);
    }
    for (int x = 0; x < GFX_W; x++)
        shade_columns[x] = (uint8_t)(255 - x / 2);
}

/* Each channel scaled and rounded by itself. */
static uint16_t cover_at_pixel(const gfx_cover_t *c, int x, int y)
{
    if (y >= c->h)
        return 0;
    uint8_t byte = c->pixels[y * (GFX_W / 2) + x / 2];
    uint16_t p = c->palette[x % 2 ? byte >> 4 : byte & 15];
    int amount = c->rows[y] * c->columns[x] / 256;
    if (amount < c->floor[y])
        amount = c->floor[y];
    double keep = (256 - amount) / 256.0;
    int r = (int)((p >> 11) * keep + 0.5), g = (int)((p >> 5 & 63) * keep + 0.5),
        b = (int)((p & 31) * keep + 0.5);
    return (uint16_t)(r << 11 | g << 5 | b);
}

/* The order of the layers, written out pixel by pixel. */
static void layers_are_combined_in_order(const gfx_scene_t *s)
{
    stream_frame(s);
    for (int x = 0; x < GFX_W; x++) {
        for (int y = 0; y < GFX_H; y++) {
            uint16_t p = s->cover         ? cover_at_pixel(s->cover, x, y)
                         : !s->app        ? 0
                         : s->app->rgb565 ? app_pixels[y * GFX_W + x]
                                          : s->app->palette ? palette[indexed[y * GFX_W + x]]
                                           : gfx_grey(level_at(x, y));
            for (int k = 0; k < s->picture_count; k++)
                p = picture_over(p, &s->pictures[k], x, y);
            p = gfx_scale565(p, 64u - s->dim);
            if (s->sheet)
                p = gfx_scale565(p, 64 - (cover_at(s->sheet, x, y) + 2) / 4);
            if (s->above)
                p = picture_over(p, s->above, x, y);
            if (s->white)
                p = gfx_white565(p, level_at(x, y));
            CHECK_EQ(frame[x * COLUMN + y], p);
        }
    }
}

static void any_range_gives_the_same_pixels(const gfx_scene_t *s)
{
    _Alignas(16) uint16_t part[16 * COLUMN + 1];
    stream_frame(s);
    for (int x = 0; x < GFX_W; x += 8) {
        for (int n = 8; n <= 16 && x + n <= GFX_W; n += 8) {
            part[n * COLUMN] = 0xbeef;
            gfx_stream(s, x, n, part);
            CHECK_EQ(part[n * COLUMN], 0xbeef);
            for (int i = 0; i < n; i++)
                CHECK(!memcmp(part + i * COLUMN, frame + (x + i) * COLUMN, GFX_H * 2));
        }
    }
}

/* Six backgrounds drawn by the design kit: the grid, then every ninth column of the result. */
static void background_matches_the_design(void)
{
    static uint16_t want[27 * GFX_H];
    FILE *f = fopen("tests/data/stream-backdrop.ref", "rb");
    CHECK(f != NULL);
    if (!f)
        return;
    for (int k = 0; k < 6; k++) {
        gfx_backdrop_t b;
        CHECK_EQ(fread(&b, 1, 45, f), 45);
        fgetc(f);
        CHECK_EQ(fread(want, 2, 27 * GFX_H, f), 27 * GFX_H);
        stream_frame(&(gfx_scene_t){.backdrop = &b});
        int same = 0;
        for (int i = 0; i < 27; i++) {
            for (int y = 0; y < GFX_H; y++) {
                uint16_t p = frame[i * 9 * COLUMN + y], q = want[i * GFX_H + y];
                same += p == q;
                CHECK(abs((p >> 11) - (q >> 11)) <= 1);
                CHECK(abs((p >> 5 & 63) - (q >> 5 & 63)) <= 1);
                CHECK(abs((p & 31) - (q & 31)) <= 1);
            }
        }
        CHECK(same >= 27 * GFX_H * 995 / 1000);
    }
    fclose(f);
}

static void extreme_backgrounds_stay_in_range(void)
{
    gfx_backdrop_t b;
    for (int k = 0; k < 40; k++) {
        for (size_t i = 0; i < sizeof b; i++)
            ((uint8_t *)&b)[i] = k == 0 ? 0 : k == 1 ? 255 : rand() % 2 ? 255 : 0;
        stream_frame(&(gfx_scene_t){.backdrop = &b});
        for (int x = 0; k < 2 && x < GFX_W; x++)
            for (int y = 0; y < GFX_H; y++)
                CHECK_EQ(frame[x * COLUMN + y], k ? 0xffff : 0);
    }
}

int main(void)
{
    fill();
    fill_cover();
    gfx_cover_t whole = cover;
    whole.h = GFX_H;
    gfx_round_t button = {GFX_FX(12), GFX_FX(66), GFX_FX(62), GFX_FX(22), GFX_FX(11)};
    gfx_picture_t pictures[2] = {
        {{cover_pixels, 96, 96, 96}, 124, 27, GFX_FX(13), 0},
        {{cover_pixels, 96, 96, 96}, 229, 60, GFX_FX(13), 37},
    };
    /* A small picture on a sheet, partly above the top edge, and one cut by the left edge. */
    gfx_picture_t thumb = {{cover_pixels + 5, 34, 34, 96}, 14, -9, GFX_FX(8), 0};
    gfx_picture_t left = {{cover_pixels, 40, 50, 96}, -21, 90, GFX_FX(8), 64};
    gfx_round_t sheet = {GFX_FX(12), GFX_FX(17), GFX_FX(216), GFX_FX(101), GFX_FX(18)};
    gfx_round_t sliding = {GFX_FX(8), GFX_FX(-10.4), GFX_FX(224), GFX_FX(43.3), GFX_FX(14)};
    /* The volume bar, then sheets at odd and fractional places, cut by every edge of the screen. */
    gfx_round_t bar = {GFX_FX(20), GFX_FX(3), GFX_FX(200), GFX_FX(22), GFX_FX(9)};
    gfx_round_t odd = {GFX_FX(19), GFX_FX(33), GFX_FX(201), GFX_FX(69), GFX_FX(18)};
    gfx_round_t fractions = {GFX_FX(20.6), GFX_FX(17.3), GFX_FX(199.1), GFX_FX(100.7), GFX_FX(9.5)};
    gfx_round_t left_bottom = {GFX_FX(-7.5), GFX_FX(101.2), GFX_FX(60.3), GFX_FX(50), GFX_FX(11)};
    gfx_round_t right_top = {GFX_FX(203.7), GFX_FX(-20.5), GFX_FX(51), GFX_FX(60.9), GFX_FX(20)};
    gfx_round_t thin = {GFX_FX(-3), GFX_FX(60.5), GFX_FX(246), GFX_FX(0.6), 0};
    /* The picture of the strip in its place on the sheet. */
    gfx_picture_t strip = {{cover_pixels + 3, 34, 34, 96}, 14, -4, GFX_FX(8), 32};

    gfx_scene_t scenes[] = {
        {0},
        {.white = white},
        {.app = &plain},
        {.app = &small},
        {.app = &mono},
        {.app = &mono, .dim = 46, .sheet = &odd, .white = white},
        {.app = &small, .dim = 64, .white = white},
        {.app = &plain, .dim = 46, .sheet = &sheet, .white = white},
        {.app = &plain, .sheet = &sliding, .white = white},
        {.app = &plain, .pictures = pictures, .picture_count = 2, .white = white},
        {.pictures = pictures, .picture_count = 2, .dim = 10, .white = white},
        {.app = &plain, .dim = 46, .sheet = &sliding, .above = &thumb, .white = white},
        {.sheet = &sliding, .above = &thumb, .white = white},
        {.app = &plain, .sheet = &sliding, .above = &strip, .white = white},
        {.app = &plain, .sheet = &bar, .white = white},
        {.app = &small, .dim = 46, .sheet = &odd, .white = white},
        {.app = &plain, .dim = 1, .sheet = &fractions, .above = &thumb, .white = white},
        {.app = &plain, .dim = 64, .sheet = &left_bottom, .white = white},
        {.app = &plain, .sheet = &right_top},
        {.app = &small, .dim = 20, .sheet = &thin, .white = white},
        {.pictures = pictures, .picture_count = 2, .dim = 33, .sheet = &fractions, .white = white},
        {.above = &left},
        {.cover = &cover},
        {.cover = &whole, .white = white},
        /* The Games screen: a cover, small ones and a black button under the white layer. */
        {.cover = &cover,
         .pictures = pictures,
         .picture_count = 2,
         .sheet = &button,
         .white = white},
        {.cover = &cover, .dim = 46, .sheet = &odd, .white = white},
        {.backdrop = &(gfx_backdrop_t){{{{0}}}},
         .pictures = pictures,
         .picture_count = 2,
         .above = &left},
    };
    for (size_t i = 0; i < sizeof scenes / sizeof *scenes; i++) {
        layers_are_combined_in_order(&scenes[i]);
        any_range_gives_the_same_pixels(&scenes[i]);
    }
    background_matches_the_design();
    extreme_backgrounds_stay_in_range();
    TEST_END();
}
