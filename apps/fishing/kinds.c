/* What can be caught: how it looks, where and when it bites, how hard it pulls. */
#include <stdlib.h>
#include <string.h>

#include "fishing.h"

#define FINS(...)  ((const poly_t[]){__VA_ARGS__, {0}})
#define MARKS(...) ((const mark_t[]){__VA_ARGS__, {0}})
#define BARS(...)  ((const uint8_t[]){__VA_ARGS__, 0})

/* Fish keep their eye, mouth and gill in one place, things are only a body with marks on it. */
const kind_t kinds[KINDS] = {
    {
        .name = TEXT_PIKE,
        .body = POLY(P(0, 1), P(7, -3), P(16, -5), P(24, -8), P(44, -9.5), P(66, -8), P(82, -4),
                     P(88, -2.5), P(88, 2.5), P(80, 4), P(62, 8), P(40, 9.5), P(22, 8), P(9, 5)),
        .fins = FINS(POLY(P(86, 0), P(100, -11), P(95, 0), P(100, 11)),
                     POLY(P(66, -7), P(72, -17), P(82, -12), P(82, -3)),
                     POLY(P(66, 6), P(72, 15), P(80, 11), P(80, 3)),
                     POLY(P(26, 7), P(30, 15), P(37, 12), P(36, 8)),
                     POLY(P(50, 8), P(54, 15), P(60, 12), P(60, 7))),
        .mouth = POLY(P(0, 1.5), P(8, 1.5), P(13, 3)),
        .spots = POLY(P(30, -3), P(38, 1), P(44, -5), P(51, 0), P(57, -4.5), P(63, 1), P(69, -3.5),
                      P(75, 0), P(34, -6.5), P(81, -1)),
        .eye = P(15, -2.2),
        .eye_r = 19,
        .spot_r = 135,
        .colour = 0x5E7F35,
        .belly = 0xDDD9A0,
        .fin = 0xC8752C,
        .detail = 0xC9D27E,
        .looks = BELLY | GILL,
        .width = 45,
        .often = 12,
        .metres = 10,
        .hours = BY_DAY | BY_EVENING,
        .pull = 70,
        .cm_least = 40,
        .cm_most = 100,
        .density = 7650,
    },
    {
        .name = TEXT_PERCH,
        .body = POLY(P(0, 2), P(8, -5), P(20, -13), P(34, -18), P(50, -16), P(68, -9), P(82, -4),
                     P(82, 4), P(68, 9), P(48, 15), P(28, 14), P(10, 8)),
        .fins = FINS(POLY(P(80, 0), P(98, -13), P(93, 0), P(98, 13)),
                     POLY(P(26, -15), P(31, -29), P(37, -27), P(43, -28), P(50, -22), P(56, -13)),
                     POLY(P(58, -12), P(64, -21), P(73, -15), P(74, -7)),
                     POLY(P(58, 11), P(64, 20), P(71, 15), P(72, 7)),
                     POLY(P(30, 13), P(34, 23), P(42, 19), P(42, 13))),
        .mouth = POLY(P(0, 2.5), P(6, 3), P(9, 5)),
        .bars = BARS(30, 41, 52, 63, 73),
        .eye = P(13, -4),
        .eye_r = 27,
        .colour = 0x8E9A2E,
        .belly = 0xF0E3A4,
        .fin = 0xE2502B,
        .detail = 0x3E4B14,
        .looks = BELLY | GILL,
        .width = 45,
        .often = 22,
        .hours = BY_DAY | BY_EVENING,
        .pull = 30,
        .cm_least = 15,
        .cm_most = 40,
        .density = 11700,
    },
    {
        .name = TEXT_CARP,
        .body = POLY(P(0, 4), P(7, -4), P(19, -14), P(36, -21), P(54, -18), P(72, -9), P(84, -4),
                     P(84, 5), P(70, 11), P(50, 18), P(28, 17), P(10, 11)),
        .fins = FINS(POLY(P(82, 0), P(99, -15), P(94, 0), P(99, 15)),
                     POLY(P(32, -19), P(37, -30), P(48, -27), P(60, -23), P(72, -17), P(72, -8)),
                     POLY(P(62, 14), P(67, 23), P(75, 17), P(74, 9)),
                     POLY(P(30, 16), P(33, 26), P(42, 22), P(42, 16))),
        .mouth = POLY(P(0, 5), P(4, 6), P(6, 8)),
        .eye = P(14, -3),
        .eye_r = 25,
        .colour = 0xC98A28,
        .belly = 0xF3D894,
        .fin = 0x8C5217,
        .detail = 0x9A621A,
        .looks = BELLY | GILL | SCALES,
        .width = 45,
        .lower = 1,
        .often = 10,
        .metres = 20,
        .hours = BY_EVENING | BY_NIGHT,
        .pull = 85,
        .cm_least = 35,
        .cm_most = 90,
        .density = 16000,
    },
    {
        .name = TEXT_BOOT,
        .body = POLY(P(48, -34), P(78, -34), P(79, 0), P(82, 24), P(60, 27), P(20, 27), P(6, 24),
                     P(8, 12), P(26, 6), P(44, -4)),
        .marks = MARKS({0x1E4533, POLY(P(5, 23), P(82, 23), P(82, 31), P(5, 31))},
                       {0xE9D9A6, POLY(P(46, -35), P(80, -35), P(80, -27), P(46, -27))}),
        .colour = 0x2F6B4F,
        .width = 24,
        .lower = 1,
        .often = 5,
        .hours = ALWAYS,
        .pull = 5,
        .cm_least = 27,
        .cm_most = 33,
        .density = 26000,
    },
    {
        .name = TEXT_TROUT,
        .body = POLY(P(0, 1), P(8, -6), P(22, -12), P(40, -14), P(60, -10), P(80, -4.5), P(80, 4.5),
                     P(60, 9), P(38, 12), P(18, 10), P(6, 6)),
        .fins = FINS(POLY(P(78, 0), P(96, -12), P(93, 0), P(96, 12)),
                     POLY(P(38, -13), P(42, -23), P(52, -19), P(54, -11)),
                     POLY(P(68, -7), P(71, -12), P(75, -10), P(75, -5)),
                     POLY(P(60, 8), P(64, 17), P(71, 12), P(71, 6)),
                     POLY(P(42, 11), P(46, 19), P(53, 16), P(52, 10))),
        .mouth = POLY(P(0, 1.5), P(7, 2.5), P(11, 4)),
        .spots = POLY(P(24, -6), P(31, -2), P(37, -8), P(43, -3), P(50, -7), P(56, -2), P(63, -5),
                      P(70, -2), P(34, -10), P(47, -11)),
        .eye = P(12, -3),
        .eye_r = 23,
        .spot_r = 160,
        .colour = 0x7A8B93,
        .belly = 0xF4D9CF,
        .fin = 0xB9693F,
        .detail = 0xD4452F,
        .looks = BELLY | GILL,
        .width = 45,
        .often = 7,
        .metres = 15,
        .hours = BY_DAY | BY_EVENING,
        .pull = 60,
        .cm_least = 25,
        .cm_most = 60,
        .density = 11000,
    },
    {
        .name = TEXT_CATFISH,
        .body = POLY(P(0, 2), P(4, -6), P(16, -12), P(30, -12), P(48, -8), P(70, -5), P(94, -2),
                     P(99, 0), P(94, 4), P(70, 8), P(46, 12), P(24, 13), P(6, 9)),
        .fins = FINS(POLY(P(92, 0), P(100, -6), P(99, 0), P(100, 7)),
                     POLY(P(34, -11), P(37, -19), P(42, -17), P(43, -9)),
                     POLY(P(44, 11), P(60, 17), P(80, 12), P(94, 5), P(94, 2), P(60, 7)),
                     POLY(P(20, 11), P(22, 20), P(30, 17), P(30, 12))),
        .mouth = POLY(P(0, 2.5), P(9, 4), P(14, 3)),
        .eye = P(12, -5),
        .eye_r = 17,
        .colour = 0x4A5560,
        .belly = 0xC9CBBE,
        .fin = 0x333C46,
        .detail = 0x333C46,
        .looks = BELLY | GILL | BEARD,
        .width = 45,
        .often = 3,
        .metres = 30,
        .hours = BY_NIGHT,
        .pull = 100,
        .cm_least = 80,
        .cm_most = 200,
        .density = 6000,
    },
    {
        .name = TEXT_BREAM,
        .body = POLY(P(0, 3), P(8, -6), P(22, -20), P(38, -26), P(56, -18), P(72, -7), P(82, -4),
                     P(82, 4), P(70, 9), P(50, 21), P(30, 20), P(12, 11)),
        .fins = FINS(POLY(P(80, 0), P(98, -17), P(91, 0), P(98, 17)),
                     POLY(P(38, -24), P(46, -36), P(54, -27), P(57, -17)),
                     POLY(P(50, 20), P(58, 27), P(72, 13), P(74, 7)),
                     POLY(P(26, 19), P(28, 28), P(36, 25), P(36, 20))),
        .mouth = POLY(P(0, 4), P(4, 5), P(6, 7)),
        .eye = P(12, -4),
        .eye_r = 25,
        .colour = 0x8FA3A6,
        .belly = 0xE9EFE6,
        .fin = 0x56686E,
        .detail = 0x748A8E,
        .looks = BELLY | GILL,
        .width = 45,
        .lower = 1,
        .often = 14,
        .metres = 10,
        .hours = ALWAYS,
        .pull = 40,
        .cm_least = 30,
        .cm_most = 60,
        .density = 14000,
    },
    {
        /* One tall fin in the middle, a deep fork and red fins. */
        .name = TEXT_ROACH,
        .body = POLY(P(0, 2), P(7, -5), P(18, -13), P(32, -17), P(48, -15), P(64, -9), P(78, -4),
                     P(78, 4), P(64, 8), P(46, 13), P(28, 13), P(12, 8)),
        .fins = FINS(POLY(P(76, 0), P(97, -16), P(89, 0), P(97, 16)),
                     POLY(P(33, -16), P(40, -31), P(45, -29), P(50, -15)),
                     POLY(P(36, 12), P(40, 21), P(46, 18), P(46, 12)),
                     POLY(P(56, 10), P(60, 18), P(67, 15), P(66, 8))),
        .mouth = POLY(P(0, 2.5), P(5, 3), P(8, 4.5)),
        .eye = P(12, -3),
        .eye_r = 26,
        .colour = 0x7E929C,
        .belly = 0xE4EAE6,
        .fin = 0xD2452F,
        .looks = BELLY | GILL,
        .width = 45,
        .often = 24,
        .hours = ALWAYS,
        .pull = 20,
        .cm_least = 12,
        .cm_most = 30,
        .density = 13000,
    },
    {
        /* Long like a pike, with two fins on the back, the first one spiky. */
        .name = TEXT_ZANDER,
        .body = POLY(P(0, 1), P(6, -4), P(16, -8), P(30, -11), P(48, -11), P(66, -8), P(82, -4),
                     P(88, -2.5), P(88, 2.5), P(80, 4), P(62, 8), P(42, 10), P(22, 8), P(8, 4)),
        .fins = FINS(
            POLY(P(86, 0), P(100, -12), P(95, 0), P(100, 12)),
            POLY(P(24, -9), P(27, -21), P(31, -17), P(34, -23), P(38, -18), P(42, -23), P(47, -10)),
            POLY(P(50, -10), P(55, -20), P(66, -17), P(68, -7)),
            POLY(P(62, 7), P(66, 15), P(74, 12), P(74, 5)),
            POLY(P(26, 8), P(30, 16), P(36, 13), P(35, 8))),
        .mouth = POLY(P(0, 1.5), P(9, 2), P(13, 4)),
        .bars = BARS(32, 46, 60, 72),
        .eye = P(13, -3),
        .eye_r = 24,
        .colour = 0x7A8467,
        .belly = 0xE4E1C8,
        .fin = 0x596048,
        .detail = 0x5C6650,
        .looks = BELLY | GILL,
        .width = 45,
        .often = 5,
        .metres = 30,
        .hours = BY_EVENING | BY_NIGHT,
        .pull = 70,
        .cm_least = 40,
        .cm_most = 90,
        .density = 8000,
    },
    {
        /* A thin body in waves, with a fringe along the back half. */
        .name = TEXT_EEL,
        .body = POLY(P(0, 0), P(6, -4.5), P(18, -8.5), P(32, -7.5), P(46, -3), P(60, 0.5),
                     P(74, -1), P(88, -4), P(100, -3.5), P(100, -2.5), P(88, 0), P(74, 5),
                     P(60, 7.5), P(46, 5), P(32, 1.5), P(18, 0.5), P(6, 2.5)),
        .fins = FINS(POLY(P(44, -4), P(60, -1.5), P(74, -3.5), P(88, -7), P(101, -4.5),
                          P(101, -1.5), P(88, 2.5), P(74, 7.5), P(60, 9.5), P(44, 7))),
        .mouth = POLY(P(0, 0.5), P(3, 1), P(5, 1.5)),
        .eye = P(5, -1.5),
        .eye_r = 14,
        .colour = 0x4E4A2A,
        .fin = 0x3A3620,
        .width = 45,
        .often = 4,
        .metres = 20,
        .hours = BY_NIGHT,
        .pull = 60,
        .cm_least = 50,
        .cm_most = 110,
        .density = 1500,
    },
    {
        /* Thick and round, with a tail like a paddle. */
        .name = TEXT_TENCH,
        .body = POLY(P(0, 3), P(6, -4), P(16, -12), P(30, -16), P(46, -15), P(62, -10), P(76, -7),
                     P(82, -6), P(82, 6), P(76, 7), P(62, 11), P(44, 15), P(26, 15), P(10, 10)),
        .fins = FINS(POLY(P(80, 0), P(88, -12), P(96, -14), P(99, -7), P(98, 0), P(99, 7),
                          P(96, 14), P(88, 12)),
                     POLY(P(40, -15), P(44, -25), P(52, -26), P(58, -20), P(60, -12)),
                     POLY(P(32, 14), P(36, 24), P(44, 24), P(46, 14)),
                     POLY(P(58, 11), P(62, 19), P(70, 18), P(72, 9))),
        .mouth = POLY(P(0, 3), P(4, 4), P(6, 6)),
        .eye = P(12, -3),
        .eye_r = 20,
        .colour = 0x6C7A2C,
        .belly = 0xC9C47A,
        .fin = 0x47511F,
        .looks = BELLY | GILL,
        .width = 45,
        .often = 8,
        .metres = 5,
        .hours = BY_DAY | BY_EVENING,
        .pull = 50,
        .cm_least = 25,
        .cm_most = 55,
        .density = 15000,
    },
    {
        .name = TEXT_CAN,
        .body = POLY(P(12, -18), P(50, -19), P(88, -18), P(92, 0), P(88, 18), P(50, 19), P(12, 18),
                     P(8, 0)),
        .marks = MARKS(
            {0xC9CED1, POLY(P(6, -17), P(14, -18), P(16, 0), P(14, 18), P(6, 17), P(4, 0))},
            {0xC9CED1, POLY(P(86, -17), P(93, -17), P(96, 0), P(93, 17), P(86, 17), P(88, 0))},
            {0xF1E6C4, POLY(P(30, -5), P(70, -5), P(70, 5), P(30, 5))}),
        .colour = 0xB8432F,
        .width = 26,
        .often = 4,
        .hours = ALWAYS,
        .pull = 3,
        .cm_least = 10,
        .cm_most = 12,
        .density = 30000,
    },
    {
        .name = TEXT_BOTTLE,
        .body = POLY(P(30, -15), P(90, -15), P(96, -10), P(96, 10), P(90, 15), P(30, 15), P(18, 6),
                     P(8, 4), P(8, -4), P(18, -6)),
        .marks = MARKS({0xB98A52, POLY(P(0, -4), P(10, -4), P(10, 4), P(0, 4))},
                       {0xF1E6C4, POLY(P(40, -7), P(84, -7), P(84, 7), P(40, 7))},
                       {0xC24E3A, POLY(P(60, -7), P(63, -7), P(63, 7), P(60, 7))}),
        .colour = 0x3E8E6A,
        .width = 40,
        .often = 2,
        .metres = 25,
        .hours = ALWAYS,
        .pull = 8,
        .cm_least = 25,
        .cm_most = 30,
        .density = 25000,
    },
    {
        .name = TEXT_CROWN,
        .body = POLY(P(12, 20), P(8, -16), P(18.5, -2), P(29, -22), P(39.5, -2), P(50, -27),
                     P(60.5, -2), P(71, -22), P(81.5, -2), P(92, -16), P(88, 20)),
        .marks = MARKS({0xC98F1E, POLY(P(11, 8), P(89, 8), P(88, 20), P(12, 20))},
                       {0xC8312A, POLY(P(50, 10), P(54, 14), P(50, 18), P(46, 14))},
                       {0x2F5FA8, POLY(P(30, 10.5), P(33.5, 14), P(30, 17.5), P(26.5, 14))},
                       {0x2F5FA8, POLY(P(70, 10.5), P(73.5, 14), P(70, 17.5), P(66.5, 14))}),
        .colour = 0xE3B23C,
        .looks = SHARP,
        .width = 30,
        .often = 1,
        .metres = 50,
        .hours = ALWAYS,
        .pull = 15,
        .cm_least = 15,
        .cm_most = 20,
        .density = 200000,
    },
};

static const tenth_t whiskers[2][3] = {{P(5, 3), P(-3, 9), P(-6, 18)},
                                       {P(8, 6), P(4, 14), P(6, 23)}};

uint32_t kind_grams(int kind, int cm)
{
    return (uint32_t)((int64_t)cm * cm * cm * kinds[kind].density / 1000000);
}

static gfx_ink_t ink(uint32_t c)
{
    return (gfx_ink_t){gfx_rgb((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c), 255};
}

/* From `a` towards black by `percent`, as the pictures were made. */
static uint32_t darker(uint32_t a, int percent)
{
    uint32_t out = 0;
    for (int shift = 0; shift < 24; shift += 8)
        out |= ((a >> shift & 255) * (uint32_t)(100 - percent) + 50) / 100 << shift;
    return out;
}

static void fill(gfx_surface_t *s, const frame_t *f, poly_t p, bool smooth, uint32_t c)
{
    dot_t d[SHAPE_MAX], out[SHAPE_MAX];
    int n = shape_dots(p.p, p.n, 50, d);
    if (smooth)
        shape_fill(s, f, out, shape_smooth(d, n, true, 4, out), ink(c));
    else
        shape_fill(s, f, d, n, ink(c));
}

/* An open line through the points, smoothed. */
static void stroke(gfx_surface_t *s, const frame_t *f, const dot_t *p, int n, int steps,
                   gfx_fx_t width, uint32_t c)
{
    dot_t out[SHAPE_MAX];
    shape_line(s, f, out, shape_smooth(p, n, false, steps, out), width, ink(c));
}

/* At least `least` px, else `milli` thousandths of a unit. */
static gfx_fx_t width(const frame_t *f, int32_t least, int32_t milli)
{
    gfx_fx_t w = shape_length(f, milli);
    return w > least * 256 / 1000 ? w : least * 256 / 1000;
}

static void belly(gfx_surface_t *s, const frame_t *f, const dot_t *body, int n, uint32_t c)
{
    dot_t low[SHAPE_MAX];
    int count = 0;
    for (int i = 0; i < n && count < SHAPE_MAX / 2; i++) {
        if (body[i].y < 0)
            continue;
        int at = count++;
        for (; at > 0 && (low[at - 1].x > body[i].x ||
                          (low[at - 1].x == body[i].x && low[at - 1].y > body[i].y));
             at--)
            low[at] = low[at - 1];
        low[at] = body[i];
    }
    /* The lighter belly follows the lower edge and ends in a line closer to the middle. */
    for (int i = count - 1; i >= 0; i--)
        low[2 * count - 1 - i] = (dot_t){low[i].x, low[i].y * 42 / 100 + 500};
    shape_fill(s, f, low, 2 * count, ink(c));
}

static void bars(gfx_surface_t *s, const frame_t *f, const kind_t *k, const dot_t *body, int n)
{
    for (const uint8_t *b = k->bars; *b; b++) {
        int32_t x = *b * 1000 - 50000, up = 0, near = INT32_MAX;
        for (int i = 0; i < n; i++) {
            int32_t d = abs(body[i].x - x);
            if (body[i].y < 0 && (d < near || (d == near && body[i].y < up))) {
                near = d;
                up = body[i].y;
            }
        }
        dot_t bar[] = {
            {x - 2400, up + 1000}, {x + 2400, up + 1300}, {x + 800, 5000}, {x - 600, 5000}};
        shape_fill(s, f, bar, 4, ink(k->detail));
    }
}

static void scales(gfx_surface_t *s, const frame_t *f, const kind_t *k)
{
    for (int r = 0; r < 4; r++) {
        for (int i = 0; i < 7; i++) {
            int32_t x = 27000 + i * 7500 + r % 2 * 3700, y = -12000 + r * 5200;
            if (y <= -17000 + abs(x - 38000) * 33 / 100 || x >= 74000)
                continue;
            x -= 50000;
            dot_t arc[] = {{x + 1600, y - 2000}, {x - 1000, y}, {x + 1600, y + 2000}};
            stroke(s, f, arc, 3, 3, width(f, 900, 850), k->detail);
        }
    }
}

static void head(gfx_surface_t *s, const frame_t *f, const kind_t *k)
{
    dot_t d[SHAPE_MAX];
    int top = 0;
    for (int i = 0; i < k->body.n; i++)
        top = k->body.p[i].y > top ? k->body.p[i].y : top;
    int32_t gill = k->eye.x * 100 - 50000, half = top * 52;
    if (k->looks & GILL) {
        dot_t line[] = {{gill + 8000, -half}, {gill + 10500, 0}, {gill + 8000, half}};
        stroke(s, f, line, 3, 4, width(f, 1000, 1100), darker(k->colour, 28));
    }
    int n = shape_dots(k->mouth.p, k->mouth.n, 50, d);
    shape_line(s, f, d, n, width(f, 1000, 1100), ink(darker(k->colour, 45)));
    gfx_point_t eye = shape_point(f, (dot_t){k->eye.x * 100 - 50000, k->eye.y * 100});
    gfx_circle(s, eye.x, eye.y, shape_length(f, k->eye_r * 125), ink(0xFFF6DC));
    gfx_circle(s, eye.x, eye.y, shape_length(f, k->eye_r * 78), ink(0x10161A));
}

void kind_draw(gfx_surface_t *s, int kind, gfx_fx_t x, gfx_fx_t y, gfx_fx_t w, uint32_t flat,
               int32_t turn, bool flip)
{
    const kind_t *k = &kinds[kind];
    frame_t f = frame_at(x + w / 2, y, w, turn);
    f.flip = flip;
    uint32_t body = flat == FULL ? k->colour : flat, fin = flat == FULL ? k->fin : flat;
    for (const poly_t *p = k->fins; p && p->n; p++)
        fill(s, &f, *p, false, fin);
    dot_t d[SHAPE_MAX], outline[SHAPE_MAX];
    for (int i = 0; k->looks & BEARD && i < 2; i++)
        stroke(s, &f, d, shape_dots(whiskers[i], 3, 50, d), 4, width(&f, 1100, 1500), fin);
    int n = shape_dots(k->body.p, k->body.n, 50, d);
    if (!(k->looks & SHARP))
        n = shape_smooth(d, n, true, 4, outline);
    else
        memcpy(outline, d, sizeof(dot_t) * (size_t)n);
    shape_fill(s, &f, outline, n, ink(body));
    if (flat != FULL)
        return;

    if (k->looks & BELLY)
        belly(s, &f, outline, n, k->belly);
    if (k->bars)
        bars(s, &f, k, outline, n);
    for (int i = 0; i < k->spots.n; i++) {
        gfx_point_t c =
            shape_point(&f, (dot_t){k->spots.p[i].x * 100 - 50000, k->spots.p[i].y * 100});
        gfx_fx_t r = shape_length(&f, k->spot_r * 10);
        gfx_circle(s, c.x, c.y, r > 205 ? r : 205, ink(k->detail));
    }
    if (k->looks & SCALES)
        scales(s, &f, k);
    for (const mark_t *m = k->marks; m && m->shape.n; m++)
        fill(s, &f, m->shape, false, m->colour);
    if (k->eye_r)
        head(s, &f, k);
}

gfx_point_t kind_mouth(int kind, gfx_fx_t x, gfx_fx_t y, gfx_fx_t w, int32_t turn)
{
    const kind_t *k = &kinds[kind];
    frame_t f = frame_at(x + w / 2, y, w, turn);
    tenth_t p = k->mouth.n ? k->mouth.p[0] : k->body.p[0];
    return shape_point(&f, (dot_t){p.x * 100 - 50000, p.y * 100});
}

static void extent(poly_t p, int *top, int *bottom)
{
    for (int i = 0; i < p.n; i++) {
        *top = p.p[i].y < *top ? p.p[i].y : *top;
        *bottom = p.p[i].y > *bottom ? p.p[i].y : *bottom;
    }
}

void kind_extent(int kind, int *top, int *bottom)
{
    const kind_t *k = &kinds[kind];
    *top = *bottom = 0;
    extent(k->body, top, bottom);
    for (const poly_t *p = k->fins; p && p->n; p++)
        extent(*p, top, bottom);
    for (const mark_t *m = k->marks; m && m->shape.n; m++)
        extent(m->shape, top, bottom);
}
