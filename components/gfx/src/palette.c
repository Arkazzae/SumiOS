#include "gfx/palette.h"

/* Hues are in 1/256 of a sixth of a turn, so 1536 are a whole turn. Saturation is in 1/256.
 * Brightness is relative luminance in 1/60000, and channels in the search are in 1/256 of a step.
 */

enum {
    TURN = 1536,
    CELLS = 24, /* The picture is seen as 24 x 24 averages. */
    N = CELLS * CELLS,
    COLOURS = 7,  /* Groups of similar colours. */
    ROUNDS = 3,   /* At most, while the groups still change. */
    LUM = 5100,   /* 0.085 */
    LIMIT = 6000, /* 0.1: white on it has 7:1. */
    GREY = 31,    /* Below 0.12 of chroma the picture counts as grey. */
    VIVID = 52,   /* The second hue needs more than 0.2 of chroma. */
};

static inline int min(int a, int b)
{
    return a < b ? a : b;
}

static inline int max(int a, int b)
{
    return a > b ? a : b;
}

/* Relative luminance of a channel, every 8 steps, in 1/60000. Lines between them lie a little
 * above the curve, so the limit is kept. */
static const uint16_t linear[33] = {
    0,     146,   311,   548,   867,   1273,  1773,  2373,  3076,  3888,  4813,
    5855,  7018,  8306,  9722,  11269, 12952, 14772, 16734, 18839, 21092, 23494,
    26049, 28759, 31627, 34655, 37845, 41201, 44724, 48417, 52282, 56321, 60537,
};

/* `c` in 1/256 of a step, 0 to 255 steps. */
static unsigned light(unsigned c)
{
    unsigned i = c >> 11, part = c & 2047;
    return linear[i] + ((linear[i + 1] - linear[i]) * part >> 11);
}

static unsigned luma(const unsigned c[3])
{
    return (13933 * light(c[0]) + 46871 * light(c[1]) + 4732 * light(c[2])) >> 16;
}

/* Hue, saturation and value to channels, all in 1/256 of a step. */
static void hsv(int hue, int sat, unsigned v, unsigned out[3])
{
    static const int phase[3] = {1280, 768, 256};
    for (int i = 0; i < 3; i++) {
        int f = (phase[i] + hue) % TURN;
        int k = max(0, min(min(f, 1024 - f), 256));
        out[i] = (unsigned)((uint64_t)v * (unsigned)(65536 - sat * k) >> 16);
    }
}

static unsigned luma_at(int hue, int sat, unsigned v)
{
    unsigned c[3];
    hsv(hue, sat, v, c);
    return luma(c);
}

/* The hue at a brightness. Saturation goes only where the hue cannot get that bright. */
static void tint(int hue, int sat, unsigned lum, uint8_t out[3])
{
    unsigned lo = 0, hi = 255 * 256 + 1;
    while (hi - lo > 1) {
        unsigned mid = (lo + hi) / 2;
        if (luma_at(hue, sat, mid) <= lum)
            lo = mid;
        else
            hi = mid;
    }
    while (sat > 0 && luma_at(hue, sat, lo) * 100 < lum * 97)
        sat = max(0, sat - 5);
    unsigned c[3];
    hsv(hue, sat, lo, c);
    for (int i = 0; i < 3; i++)
        c[i] = (c[i] + 128) >> 8 << 8;
    while (luma(c) > LIMIT)
        for (int i = 0; i < 3; i++)
            c[i] -= c[i] ? 256 : 0;
    for (int i = 0; i < 3; i++)
        out[i] = (uint8_t)(c[i] >> 8);
}

typedef struct {
    int hue, sat;
} hue_t;

/* Hue, chroma and saturation of a colour, 0 to 255 per channel. */
static hue_t hue_of(const int16_t c[3], int *chroma)
{
    int hi = max(c[0], max(c[1], c[2])), d = hi - min(c[0], min(c[1], c[2]));
    *chroma = d;
    if (!d)
        return (hue_t){0, 64};
    int h = hi == c[0]   ? (c[1] - c[2]) * 256 / d
            : hi == c[1] ? (c[2] - c[0]) * 256 / d + 512
                         : (c[0] - c[1]) * 256 / d + 1024;
    return (hue_t){(h + TURN) % TURN, min(230, 64 + (230 * d + hi / 2) / hi)};
}

/* The fifteen colours: `a` on the left, `b` on the right, darker below. */
static void grid(hue_t a, hue_t b, unsigned lum, gfx_backdrop_t *out)
{
    static const uint8_t level[3][5] = {
        {100, 85, 80, 100, 115}, {70, 60, 55, 65, 80}, {30, 26, 24, 28, 34}};
    static const uint8_t mix[5] = {0, 3, 10, 17, 20}; /* In 1/20. */
    int turn = (b.hue - a.hue + TURN + TURN / 2) % TURN - TURN / 2;
    for (int x = 0; x < 5; x++) {
        int hue = (a.hue * 20 + turn * mix[x] + TURN * 20) / 20 % TURN;
        int sat = (a.sat * (20 - mix[x]) + b.sat * mix[x]) / 20;
        for (int y = 0; y < 3; y++)
            tint(hue, sat, lum * level[y][x] / 100, out->rgb[y][x]);
    }
}

/* A sum of RGB565 channels as 0 to 255. */
static int steps(unsigned sum, unsigned top, unsigned count)
{
    return (int)((sum * 255 + top * count / 2) / (top * count));
}

/* Averages of 4 x 4 pixels. A block is added in one word with the channels spread out: blue in
 * bits 0 to 10, red in 11 to 20 and green from 21. */
static void cells(const gfx_image_t *p, uint8_t out[CELLS][CELLS][3])
{
    for (int y = 0; y < CELLS; y++) {
        uint32_t sum[CELLS] = {0};
        for (int j = 0; j < 4; j++) {
            const uint16_t *row = p->pixels + (y * 4 + j) * p->stride;
            for (int x = 0; x < CELLS; x++, row += 4)
                for (int i = 0; i < 4; i++)
                    sum[x] += (row[i] | (uint32_t)row[i] << 16) & 0x07e0f81f;
        }
        for (int x = 0; x < CELLS; x++) {
            out[y][x][0] = (uint8_t)steps(sum[x] >> 11 & 1023, 31, 16);
            out[y][x][1] = (uint8_t)steps(sum[x] >> 21, 63, 16);
            out[y][x][2] = (uint8_t)steps(sum[x] & 2047, 31, 16);
        }
    }
}

/* The average of the cells within three of the edge, corners twice, as averages of 12 x 12
 * pixels along the edge would give it. In 1/16 of a step. */
static void edge(uint8_t px[CELLS][CELLS][3], int out[3])
{
    int sum[3] = {0};
    for (int a = 0; a < CELLS; a++) {
        for (int b = 0; b < 3; b++) {
            const uint8_t *band[4] = {px[b][a], px[CELLS - 1 - b][a], px[a][b],
                                      px[a][CELLS - 1 - b]};
            for (int k = 0; k < 4; k++)
                for (int i = 0; i < 3; i++)
                    sum[i] += band[k][i];
        }
    }
    for (int i = 0; i < 3; i++)
        out[i] = (sum[i] * 16 + 144) / 288;
}

static int nearest(const uint8_t p[3], const int16_t centre[COLOURS][3])
{
    int r = p[0], g = p[1], b = p[2], best = 0, d = INT32_MAX;
    for (int k = 0; k < COLOURS; k++) {
        int dr = r - centre[k][0], dg = g - centre[k][1], db = b - centre[k][2];
        int e = dr * dr + dg * dg + db * db;
        if (e < d) {
            d = e;
            best = k;
        }
    }
    return best;
}

/* The cell that would be at `rank` if the cells were sorted by key, equal keys in the order they
 * come. `high` counts the keys by their high byte. Found by the high byte, then the low byte, so
 * that no sorted copy is needed. */
static int ranked(const uint16_t key[N], const uint16_t high[256], int rank)
{
    uint16_t low[256] = {0};
    unsigned h = 0, l = 0;
    while (rank >= high[h])
        rank -= high[h++];
    for (int i = 0; i < N; i++)
        if (key[i] >> 8 == h)
            low[key[i] & 255]++;
    while (rank >= low[l])
        rank -= low[l++];
    for (int i = 0; i < N; i++)
        if (key[i] == (h << 8 | l) && rank-- == 0)
            return i;
    return 0; /* Not reached. */
}

/* Groups the cells into similar colours, starting from seven spread over the brightness. Stops
 * when the colours no longer change. */
static void group(uint8_t px[N][3], int16_t centre[COLOURS][3], int count[COLOURS])
{
    uint16_t key[N], high[256] = {0};
    for (int i = 0; i < N; i++) {
        unsigned c[3] = {px[i][0] * 256u, px[i][1] * 256u, px[i][2] * 256u};
        key[i] = (uint16_t)luma(c);
        high[key[i] >> 8]++;
    }
    for (int k = 0; k < COLOURS; k++) {
        int at = ranked(key, high, k * (N - 1) / (COLOURS - 1));
        for (int c = 0; c < 3; c++)
            centre[k][c] = px[at][c];
    }
    for (int round = 0; round < ROUNDS; round++) {
        bool moved = false;
        int sum[COLOURS][3] = {{0}};
        for (int k = 0; k < COLOURS; k++)
            count[k] = 0;
        for (int i = 0; i < N; i++) {
            int k = nearest(px[i], centre);
            count[k]++;
            for (int c = 0; c < 3; c++)
                sum[k][c] += px[i][c];
        }
        for (int k = 0; k < COLOURS; k++) {
            for (int c = 0; c < 3 && count[k]; c++) {
                int16_t v = (int16_t)((sum[k][c] + count[k] / 2) / count[k]);
                moved = moved || v != centre[k][c];
                centre[k][c] = v;
            }
        }
        if (!moved)
            break;
    }
}

/* chroma ^ 1.4, every 16 steps. */
static uint32_t vivid(int chroma)
{
    static const uint16_t power[17] = {0,    49,   128,  226,  338,  462,  596,  739, 891,
                                       1051, 1218, 1392, 1573, 1759, 1951, 2149, 2353};
    int i = chroma >> 4, part = chroma & 15;
    return power[i] + (uint32_t)((power[i + 1] - power[i]) * part >> 4);
}

void gfx_palette(const gfx_image_t *picture, gfx_backdrop_t *out)
{
    uint8_t px[CELLS][CELLS][3];
    int16_t centre[COLOURS][3];
    int count[COLOURS], chroma[COLOURS];
    hue_t hue[COLOURS];
    cells(picture, px);
    group((uint8_t(*)[3])px, centre, count); /* The cells in one row. */

    /* The main colour has the most of count ^ 0.5 * chroma ^ 1.4, compared squared. */
    int main = 0;
    uint64_t best = 0;
    for (int k = 0; k < COLOURS; k++) {
        hue[k] = hue_of(centre[k], &chroma[k]);
        uint64_t score = (uint64_t)count[k] * vivid(chroma[k]) * vivid(chroma[k]);
        if (score > best) {
            best = score;
            main = k;
        }
    }
    hue_t a = hue[main], b = a;
    if (chroma[main] < GREY) {
        a = b = (hue_t){0, 0};
    } else {
        /* The second is a related hue, 12 to 70 degrees away: count ^ 0.5 * chroma ^ 2. */
        uint64_t second = 0;
        for (int k = 0; k < COLOURS; k++) {
            int turn = (hue[k].hue - a.hue + TURN + TURN / 2) % TURN - TURN / 2;
            int degrees15 = (turn < 0 ? -turn : turn) * 15; /* 15/64 of a degree per unit. */
            uint64_t c2 = (uint64_t)chroma[k] * (unsigned)chroma[k];
            uint64_t score = (uint64_t)count[k] * c2 * c2;
            if (degrees15 > 12 * 64 && degrees15 < 70 * 64 && chroma[k] >= VIVID &&
                score > second) {
                second = score;
                b = (hue_t){(a.hue + max(-179, min(179, turn)) + TURN) % TURN, hue[k].sat};
            }
        }
    }

    /* A background as bright as the edge of the picture would hide the edge. */
    unsigned lum = LUM;
    uint8_t main_tint[3];
    int around[3], gap = 0;
    tint(a.hue, a.sat, lum, main_tint);
    edge(px, around);
    for (int i = 0; i < 3; i++)
        gap += around[i] > main_tint[i] * 16 ? around[i] - main_tint[i] * 16
                                             : main_tint[i] * 16 - around[i];
    if (gap < 110 * 16)
        lum = lum * 2 / 5;
    grid(a, b, lum, out);
}

void gfx_palette_colour(uint16_t colour, gfx_backdrop_t *out)
{
    int16_t c[3] = {(int16_t)steps(colour >> 11, 31, 1), (int16_t)steps(colour >> 5 & 63, 63, 1),
                    (int16_t)steps(colour & 31, 31, 1)};
    int chroma;
    hue_t a = hue_of(c, &chroma);
    if (chroma < GREY)
        a = (hue_t){0, 0};
    grid(a, a, LUM, out);
}
