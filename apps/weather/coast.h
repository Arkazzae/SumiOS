/* One coast, painted for any weather and hour, back to front in whole pixels.
 *
 * The painter stays within the clip of the surface, so a view that shows only a part of the scene
 * pays only for that part. */
#pragma once

#include <math.h>
#include <stdlib.h>

#include "reader.h"
#include "sumios.h"

typedef enum { SUN, CLOUD, RAIN, SNOW, STORM, FOG, KINDS } kind_t;

/* Hours of the day in the time of the place. */
typedef struct {
    float rise, set;
} sun_t;

typedef struct {
    kind_t kind;
    float hour;
    sun_t sun;
    land_t land;
    int horizon; /* Row of the scene. */
    int down;    /* Rows the whole scene is moved down. */
    /* A colour over the whole scene, 0 to 1 of it. It costs nothing, because it goes into the
     * colours before they are painted. */
    unsigned tint;
    float over;
} scene_t;

enum { TOP, MIDDLE, LIGHT, WATER, LAND, TONES };
typedef struct {
    unsigned tone[TONES]; /* 0xRRGGBB, from the zenith to the ground. */
} palette_t;

static kind_t kind_of(int code)
{
    if (code >= 95)
        return STORM;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86)
        return SNOW;
    if (code >= 50)
        return RAIN;
    if (code >= 45)
        return FOG;
    return code >= 2 ? CLOUD : SUN;
}

static unsigned blend(unsigned a, unsigned b, float t)
{
    int k = (int)(t * 256 + 0.5f);
    k = k < 0 ? 0 : k > 256 ? 256 : k;
    unsigned out = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        int x = (int)(a >> shift & 255), y = (int)(b >> shift & 255);
        out |= (unsigned)(x + ((y - x) * k + 128) / 256) << shift;
    }
    return out;
}

static uint16_t pixel(unsigned rgb)
{
    return gfx_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb);
}

/* How much of the night, the golden hour and the day there is, from the real sunrise and sunset. */
static palette_t palette(const scene_t *c)
{
    static const palette_t night = {{0x090F30, 0x283778, 0x68A6CA, 0x253E75, 0x080F28}},
                           gold = {{0x422866, 0xE75E75, 0xFFCA71, 0xC34665, 0x1A183B}};
    static const palette_t days[KINDS] = {
        [SUN] = {{0x08528C, 0x21A6DB, 0xFFEFBF, 0x0789AA, 0x092E49}},
        [CLOUD] = {{0x2B4A6B, 0x6E9DB8, 0xE9EFE6, 0x4F8298, 0x123044}},
        [RAIN] = {{0x102642, 0x386785, 0xA2E3DD, 0x27738B, 0x102337}},
        [SNOW] = {{0x374779, 0x839AC6, 0xFFE6D9, 0x799AC0, 0x243257}},
        [STORM] = {{0x1E153E, 0x594187, 0xF3A4B9, 0x594B94, 0x171632}},
        [FOG] = {{0x364459, 0x93AEB0, 0xFFE0B2, 0x839795, 0x273B49}},
    };
    float a = c->hour - c->sun.rise, b = c->sun.set - c->hour, up = a < b ? a : b;
    palette_t p;
    for (int i = 0; i < TONES; i++) {
        unsigned day = days[c->kind].tone[i];
        if (c->kind != SUN)
            p.tone[i] = blend(blend(day, night.tone[i], .72f), day, (up + 1) / 1.5f);
        else if (up < 0)
            p.tone[i] = blend(night.tone[i], gold.tone[i], up + 1);
        else
            p.tone[i] = blend(gold.tone[i], day, (up - .5f) / 1.4f);
    }
    return p;
}

/* What the painting functions share. The colours are ready for the panel. */
typedef struct {
    gfx_surface_t *s;
    int down;
    unsigned seed, tint;
    float over;
    uint16_t tone[TONES];
} brush_t;

static uint16_t tinted(const brush_t *b, unsigned rgb)
{
    return pixel(blend(rgb, b->tint, b->over));
}

/* What is outside the clip costs no call into the system. */
static void block(const brush_t *b, int x, int y, int w, int h, uint16_t colour, int alpha)
{
    const gfx_rect_t *c = &b->s->clip;
    y += b->down;
    if (x < c->x + c->w && x + w > c->x && y < c->y + c->h && y + h > c->y)
        gfx_rect(b->s, x, y, w, h, (gfx_ink_t){colour, (uint8_t)alpha});
}

/* Repeatable grain, waves and showers, also when only a part is painted again. */
static int scatter(brush_t *b, int below)
{
    b->seed = b->seed * 1664525u + 1013904223u;
    return (int)((b->seed >> 16) % (unsigned)below);
}

static void beacon(const brush_t *b, int h, bool lit)
{
    int y = h - 36;
    uint16_t land = b->tone[LAND], ray = tinted(b, 0xFFDF8B), red = tinted(b, 0xFA4939),
             cream = tinted(b, 0xFFF0D7);
    if (lit) {
        for (int i = 0; i < 80; i++)
            block(b, 201 - i, y + 3 - i / 9, 1, 2 + i / 5, ray, 160 - 2 * i);
        gfx_circle(b->s, GFX_FX(204), GFX_FX(y + 4 + b->down), GFX_FX(8),
                   (gfx_ink_t){tinted(b, 0xFFBE5B), 61});
    }
    block(b, 204, y - 5, 1, 5, land, 255);
    block(b, 201, y, 7, 7, land, 255);
    block(b, 202, y + 2, 5, 4, tinted(b, lit ? 0xFFEF9D : 0x84BCCC), 255);
    block(b, 199, y, 11, 2, land, 255);
    block(b, 202, y - 2, 5, 2, land, 255);
    block(b, 197, y + 7, 15, 2, land, 255);
    for (int i = 0; i < 22; i++) {
        int x = 200 - (i >> 3);
        block(b, x, y + 9 + i, 409 - x * 2, 1, i >= 7 && i < 14 ? red : cream, lit ? 200 : 255);
        block(b, 205, y + 9 + i, 204 - x, 1, land, 136);
    }
    block(b, 203, y + 12, 2, 3, land, 255);
    block(b, 203, y + 24, 3, 5, land, 255);
}

static void skyline(const brush_t *b, int h, bool lit)
{
    static const uint8_t heights[] = {10, 15, 26, 13, 30, 44, 21, 14, 33, 25, 16};
    uint16_t window = lit ? tinted(b, 0xFFCA72) : b->tone[LIGHT];
    for (int i = 0; i < 11; i++) {
        int x = 155 + 8 * i, y = h - heights[i];
        block(b, x, y, 9, heights[i], b->tone[i % 2 ? LAND : TOP], 255);
        if (i == 5)
            block(b, x + 5, y - 11, 1, 12, b->tone[LAND], 255);
        for (int j = y + 3; j < h - 4; j += 4)
            block(b, x + 2 + j % 3, j, 3, 1, window, j % 5 ? 150 : 40);
    }
}

/* Sun or moon on its real way: low in winter, high in summer. Returns its column. */
static int light(const brush_t *b, const scene_t *c, const palette_t *p, bool night)
{
    int h = c->horizon, r = night ? 9 : 15;
    float day = c->sun.set - c->sun.rise;
    float way = night ? fmodf(c->hour - c->sun.set + 120, 24) / (24 - day)
                      : (c->hour - c->sun.rise) / day;
    float high = 24 + (day - 7.4f) * 3.7f; /* 24 rows for 7.4 hours of day, 60 for 17.1. */
    high = night ? 38 : high < 16 ? 16 : high > 62 ? 62 : high;
    way = way < 0 ? 0 : way > 1 ? 1 : way;
    float from = night ? 100 : 92;
    int x = (int)(from + (196 - from) * way + .5f);
    int y = (int)floorf((float)h + 6.5f - sinf(way * 3.14159265f) * high);
    if (c->kind != SUN && c->kind != FOG && (c->kind != SNOW || night))
        return x;

    gfx_rect_t clip = b->s->clip, above = clip;
    if (above.y + above.h > h + b->down)
        above.h = (int16_t)(h + b->down > above.y ? h + b->down - above.y : 0);
    gfx_surface_clip(b->s, &above);
    uint16_t glow = tinted(b, night ? 0xE8F0FF : 0xFFF1B6);
    bool clear = c->kind == SUN;
    y += b->down;
    for (int i = 3; i >= 0; i--)
        gfx_circle(b->s, GFX_FX(x), GFX_FX(y), GFX_FX(r + 5 * i),
                   (gfx_ink_t){glow, i ? (clear ? 23 : 8) : (clear ? 255 : 89)});
    if (night && clear) {
        unsigned sky = blend(p->tone[TOP], p->tone[MIDDLE], (float)(y - b->down) * 2 / (float)h);
        gfx_circle(b->s, GFX_FX(x + 4), GFX_FX(y - 3), GFX_FX(r - 1),
                   (gfx_ink_t){tinted(b, sky), 217});
    }
    gfx_surface_clip(b->s, &clip);
    return x;
}

static void coast(gfx_surface_t *s, const scene_t *c)
{
    int h = c->horizon;
    palette_t p = palette(c);
    brush_t b = {.s = s, .down = c->down, .seed = 41, .tint = c->tint, .over = c->over};
    uint16_t white = tinted(&b, 0xFFFFFF);
    for (int i = 0; i < TONES; i++)
        b.tone[i] = tinted(&b, p.tone[i]);
    kind_t kind = c->kind;
    bool night = c->hour < c->sun.rise - .5f || c->hour > c->sun.set + .5f;
    bool wet = kind == RAIN || kind == STORM;
    bool lit = wet || kind == FOG || c->hour < c->sun.rise + 1 || c->hour > c->sun.set - 1;

    for (int y = 0; y < GFX_ROWS; y++) {
        int row = y + b.down;
        if (row < s->clip.y || row >= s->clip.y + s->clip.h)
            continue;
        const unsigned *t = &p.tone[y * 2 < h ? TOP : y < h ? MIDDLE : WATER];
        float k = y < h ? (float)(y * 2 % h) / (float)h : (float)(y - h) * 13 / 255;
        block(&b, 0, y, GFX_W, 1, tinted(&b, blend(t[0], t[1], k)), 255);
    }

    if (night && !wet && kind != FOG)
        for (int i = 0; i < 60; i++) {
            int x = scatter(&b, 240), y = scatter(&b, h - 14);
            block(&b, x, y, 1, 1, white, kind == SUN ? 190 : 50);
        }
    int shine = light(&b, c, &p, night);

    /* Staggered cloud banks, broken up along the lower edge. */
    for (int i = 0; i < (kind == SUN ? 7 : 38); i++) {
        int x = scatter(&b, 260) - 20, y = scatter(&b, h - 20) + 10, w = 16 + scatter(&b, 41);
        int depth = kind == SUN ? 2 : 3 + scatter(&b, 8);
        for (int j = 0; j < depth; j++) {
            int edge = j * j / 3 + scatter(&b, 3);
            if (w > 2 * edge)
                block(&b, x + edge, y - j, w - edge * 2, 1,
                      wet ? b.tone[TOP] : night ? b.tone[MIDDLE] : white,
                      kind == CLOUD ? 125 : wet ? 74 : 42);
        }
    }
    if (kind == STORM)
        for (int i = 0; i < 40; i++) {
            int x = 154 - (i >> 1) + (i >= 18 ? 9 : 0);
            block(&b, x - 3, h - 49 + i, 9, 1, white, 40);
            block(&b, x, h - 49 + i, i == 18 ? 11 : i < 24 ? 3 : 1, 1, white, 255);
        }

    /* The far shore, its waves and the way of the light on them. */
    for (int x = 0; x < GFX_W; x++) {
        int high = abs(x - 155) / 5 + scatter(&b, 3);
        if (c->land == HILLS)
            high += 28 - abs(x % 60 - 30);
        block(&b, x, h - high, 1, high, b.tone[TOP], 105);
    }
    for (int i = 0; i < 120; i++) {
        int x = scatter(&b, 240), y = h + scatter(&b, 22);
        block(&b, x, y, 2 + scatter(&b, 16), 1, b.tone[LIGHT], 60);
    }
    if (!wet)
        for (int i = 0; i < 16; i++) {
            int x = shine - 14 + scatter(&b, 15), alpha = (night ? 110 : 192) - i * 10;
            int w = 8 + scatter(&b, 16);
            if (alpha > 0)
                block(&b, x, h + i, w, 1, b.tone[LIGHT], alpha);
        }

    if (c->land == SEA)
        beacon(&b, h, lit);
    else if (c->land == CITY)
        skyline(&b, h, lit);
    for (int x = 165; x < GFX_W; x++) {
        int y = h + 10 - ((x - 165) >> 1) + scatter(&b, 3);
        if (x > 198 && x < 222)
            y = h - 7 + scatter(&b, 2);
        block(&b, x, y, 1, GFX_ROWS - y, b.tone[LAND], 255);
        if (kind == SNOW)
            block(&b, x, y, 1, 2, white, 255);
    }

    if (kind == FOG)
        for (int i = 0; i < 28; i++)
            block(&b, 0, h - 20 + i, GFX_W, 1, b.tone[LIGHT], night ? 6 * i * 2 / 5 : 6 * i);
    uint16_t drop = tinted(&b, 0xC0EAFF);
    if (wet || kind == SNOW)
        for (int i = 0; i < 110; i++) {
            int x = scatter(&b, 240), y = scatter(&b, h + 14);
            if (wet) {
                for (int j = 0; j < 6; j++)
                    block(&b, x - (j >> 1), y + j, 1, 1, drop, 40 + i % 4 * 39);
            } else {
                block(&b, x, y, 1 + i % 2, 1 + i % 2, white, 255);
            }
        }
}
