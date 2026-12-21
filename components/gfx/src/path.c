#include "gfx/path.h"
#include "gfx/sine.h"

#include <string.h>

#include "gfx/color.h"

/* Outlines are cut into straight lines and filled band by band. Every line adds the area it leaves
 * to its right to the cells it crosses, as differences along the row; summing a row from the left
 * gives the signed coverage, and its size, cut at one pixel, gives non-zero winding.
 *
 * Positions are in 1/256 px (gfx_fx_t), areas in 1/65536 px². The working memory, CELLS cells, one
 * row of coverage and KEPT points, is on the stack, so tasks can draw at the same time. The deepest
 * call, a polyline, needs about 4.9 KB of stack. */

enum { CELLS = 640, ROWS_MAX = 64, KEPT = 160 };

#define TOLERANCE 26 /* How far a curve may be from its lines: 0.1 px. */
#define BIG GFX_FX(4096) /* Larger icons are not drawn, larger radii and widths are cut. */
#define LONG (1 << 15) /* Longer lines are cut first, so that nothing in line() overflows. */
#define FAR (1 << 29)  /* Points are moved no further than this, about 2 million px. */

/* The first band keeps the lines of the outline, so that the others need not work them out again.
 * A contour starts after a point whose x is BREAK. */
#define BREAK INT32_MIN

typedef struct {
    int32_t *cell;
    int stride; /* Cells per row: one more than the band is wide. */
    int32_t left, right, top, bottom;
    gfx_point_t *kept; /* NULL when the outline is not being kept. */
    int count;         /* Points kept, or more than KEPT when they do not fit. */
} band_t;

static inline int32_t min(int32_t a, int32_t b)
{
    return a < b ? a : b;
}

static inline int32_t max(int32_t a, int32_t b)
{
    return a > b ? a : b;
}

static inline int32_t far(int64_t v)
{
    return (int32_t)(v < -FAR ? -FAR : v > FAR ? FAR : v);
}

/* A piece of a line inside one row, `d` high (negative going up), from xa to xb relative to the
 * left of the band and inside it. `k` is |dy / dx| in 1/65536 with the sign of d. */
static inline void cells(int32_t *acc, int32_t xa, int32_t xb, int32_t d, int32_t k)
{
    int32_t x0 = min(xa, xb), x1 = max(xa, xb);
    int c0 = x0 >> 8, c1 = (x1 - 1) >> 8;
    int32_t total = d * 256;
    if (c1 <= c0) {
        int32_t a = d * ((c0 + 1) * 512 - x0 - x1) / 2;
        acc[c0] += a;
        acc[c0 + 1] += total - a;
        return;
    }
    int32_t t0 = (c0 + 1) * 256 - x0, t1 = x1 - c1 * 256;
    int32_t prev = (k * t0 / 256) * t0 / 512;
    acc[c0] += prev;
    for (int c = c0 + 1; c < c1; c++) {
        int32_t area = k * (t0 + (c - c0 - 1) * 256 + 128) / 256;
        acc[c] += area - prev;
        prev = area;
    }
    int32_t last = (k * t1 / 256) * t1 / 512;
    acc[c1] += total - last - prev;
    acc[c1 + 1] += last;
}

/* The same for a piece that leaves the band sideways: what is left of the band counts as a
 * vertical line at its edge, what is right of it does not count. */
static void cells_cut(int32_t *acc, int32_t w, int32_t xa, int32_t xb, int32_t d, int32_t k)
{
    int32_t x0 = min(xa, xb), x1 = max(xa, xb);
    if (x1 <= 0) {
        acc[0] += d * 256;
        return;
    }
    if (x0 >= w)
        return;
    if (x0 < 0) {
        int32_t part = (int32_t)((int64_t)-x0 * k >> 16);
        part = d < 0 ? max(part, d) : min(part, d);
        acc[0] += part * 256;
        d -= part;
        x0 = 0;
    }
    if (x1 > w) {
        int32_t part = (int32_t)((int64_t)(x1 - w) * k >> 16);
        d -= d < 0 ? max(part, d) : min(part, d);
        x1 = w;
    }
    cells(acc, x0, x1, d, k);
}

static void line(band_t *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1);

static void piece(band_t *b, int64_t x0, int64_t y0, int64_t x1, int64_t y1, int32_t dir)
{
    if (dir > 0)
        line(b, (int32_t)x0, (int32_t)y0, (int32_t)x1, (int32_t)y1);
    else
        line(b, (int32_t)x1, (int32_t)y1, (int32_t)x0, (int32_t)y0);
}

/* A line from y0 down to y1 that is too long for the arithmetic of line(): it is cut to the rows of
 * the band, then where it crosses the sides of the band, and halved if what is left is still too
 * wide. Points are never more than FAR away, so nothing here overflows. */
static void long_line(band_t *b, int64_t x0, int64_t y0, int64_t x1, int64_t y1, int32_t dir)
{
    int64_t dx = x1 - x0, dy = y1 - y0;
    if (y1 > b->bottom) {
        x1 = x0 + (b->bottom - y0) * dx / dy;
        y1 = b->bottom;
    }
    if (y0 < b->top) {
        x0 += (b->top - y0) * dx / dy;
        y0 = b->top;
    }
    dx = x1 - x0;
    dy = y1 - y0;
    int64_t cut[2] = {b->left, b->right}, xa = x0, ya = y0;
    if (dx < 0) {
        cut[0] = b->right;
        cut[1] = b->left;
    }
    for (int i = 0; i < 2; i++) {
        if ((cut[i] - xa) * (cut[i] - x1) < 0) {
            int64_t y = y0 + (cut[i] - x0) * dy / dx;
            piece(b, xa, ya, cut[i], y, dir);
            xa = cut[i];
            ya = y;
        }
    }
    if (x1 - xa >= LONG || xa - x1 >= LONG) {
        int64_t mx = (xa + x1) / 2, my = (ya + y1) / 2;
        piece(b, xa, ya, mx, my, dir);
        xa = mx;
        ya = my;
    }
    piece(b, xa, ya, x1, y1, dir);
}

static void line(band_t *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    int32_t dir = 1;
    if (y0 == y1)
        return;
    if (y0 > y1) {
        int32_t t = x0;
        x0 = x1;
        x1 = t;
        t = y0;
        y0 = y1;
        y1 = t;
        dir = -1;
    }
    if (y1 <= b->top || y0 >= b->bottom || min(x0, x1) >= b->right)
        return;
    /* Points are never more than FAR away, so these fit. */
    int32_t dx = x1 - x0, dy = y1 - y0;
    if (max(x0, x1) > b->left && (dx >= LONG || dx <= -LONG || dy >= LONG)) {
        long_line(b, x0, y0, x1, y1, dir);
        return;
    }
    int32_t y = max(y0, b->top), end = min(y1, b->bottom);
    int32_t *row = b->cell + ((y - b->top) >> 8) * b->stride;
    int32_t w = b->right - b->left;
    if (max(x0, x1) <= b->left) {
        /* Left of the band only the height counts. */
        for (; y < end; row += b->stride) {
            int32_t next = min((y | 255) + 1, end);
            row[0] += (next - y) * dir * 256;
            y = next;
        }
        return;
    }
    int32_t dxdy = dx * 65536 / dy;
    int32_t k = dx ? dy * 65536 / (dx < 0 ? -dx : dx) : 0;
    k = min(k, 1 << 22) * dir;
    x0 -= b->left;
    x1 -= b->left;
    int32_t xa = x0 + (y - y0) * dxdy / 65536;
    for (; y < end; row += b->stride) {
        int32_t next = min((y | 255) + 1, end);
        int32_t xb = next == y1 ? x1 : x0 + (next - y0) * dxdy / 65536;
        if ((uint32_t)xa <= (uint32_t)w && (uint32_t)xb <= (uint32_t)w)
            cells(row, xa, xb, (next - y) * dir, k);
        else
            cells_cut(row, w, xa, xb, (next - y) * dir, k);
        xa = xb;
        y = next;
    }
}

static void blend(gfx_surface_t *s, int x, int y, const uint8_t *cover, int i, int j, gfx_ink_t ink)
{
    while (i < j && !cover[i])
        i++;
    while (j > i && !cover[j - 1])
        j--;
    gfx_blend_row(s, x + i, y, j - i, cover + i, ink);
}

/* `n` pixels of one coverage. */
static void run(gfx_surface_t *s, int x, int y, int n, uint8_t c, gfx_ink_t ink)
{
    if (c) {
        ink.alpha = (uint8_t)gfx_div255(c * ink.alpha + 127);
        gfx_blend_row(s, x, y, n, NULL, ink);
    }
}

/* One row of cells. The coverage changes only at cells that hold a difference, so it is the same
 * from each of them to the next. Long runs are drawn whole, the pixels between them are blended
 * one by one. A run is long from 4 pixels, or from 16 when nothing is drawn. Clears the row.
 * Out of line, so that its loop does not share the large frame of fill(). */
__attribute__((noinline)) static void row_out(gfx_surface_t *s, int x, int y, int32_t *row,
                                              int w, uint8_t *cover, gfx_ink_t ink)
{
    int32_t sum = 0;
    int start = 0, from = 0;
    uint8_t c = 0;
    for (int i = 0; i < w; i++) {
        if (row[i]) {
            if (i - from >= (c ? 4 : 16)) {
                blend(s, x, y, cover, start, from, ink);
                run(s, x + from, y, i - from, c, ink);
                start = i;
            }
            sum += row[i];
            row[i] = 0;
            int32_t v = sum < 0 ? -sum : sum;
            c = v >= 65536 ? 255 : (uint8_t)((v * 255 + 32768) >> 16);
            from = i;
        }
        cover[i] = c;
    }
    row[w] = 0;
    if (w - from >= (c ? 4 : 16)) {
        blend(s, x, y, cover, start, from, ink);
        run(s, x + from, y, w - from, c, ink);
    } else {
        blend(s, x, y, cover, start, w, ink);
    }
}

static void replay(band_t *b, const gfx_point_t *p, int count)
{
    int32_t x = 0, y = 0;
    for (const gfx_point_t *end = p + count; p < end; p++) {
        if (p->x == BREAK)
            p++;
        else if (max(y, p->y) > b->top && min(y, p->y) < b->bottom)
            line(b, x, y, p->x, p->y);
        x = p->x;
        y = p->y;
    }
}

/* Draws one band after another. `outline` adds every line of the shape to the band. */
typedef void outline_fn(band_t *b, const void *shape);

static void fill(gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1, gfx_ink_t ink,
                 outline_fn *outline, const void *shape)
{
    const gfx_rect_t *c = &s->clip;
    int c0 = max(x0 >> 8, c->x), c1 = min((x1 >> 8) + 1, c->x + c->w);
    int r0 = max(y0 >> 8, c->y), r1 = min((y1 >> 8) + 1, c->y + c->h);
    if (c0 >= c1 || r0 >= r1 || !ink.alpha)
        return;

    int32_t cell[CELLS];
    uint8_t cover[GFX_W];
    gfx_point_t kept[KEPT];
    int count = -1;
    memset(cell, 0, sizeof cell);
    for (int x = c0; x < c1; x += GFX_W) {
        int w = min(GFX_W, c1 - x);
        int rows = min(CELLS / (w + 1), ROWS_MAX);
        for (int y = r0; y < r1; y += rows) {
            int n = min(rows, r1 - y);
            band_t b = {cell, w + 1, x * 256, (x + w) * 256, y * 256, (y + n) * 256, NULL, 0};
            if (count < 0) {
                b.kept = n < r1 - y || x + w < c1 ? kept : NULL;
                outline(&b, shape);
                count = b.count;
            } else if (count > KEPT) {
                outline(&b, shape);
            } else {
                replay(&b, kept, count);
            }
            for (int r = 0; r < n; r++)
                row_out(s, x, y + r, cell + r * b.stride, w, cover, ink);
        }
    }
}

/* A pen draws closed contours. */
typedef struct {
    band_t *band;
    int32_t x, y, x0, y0;
} pen_t;

static void keep(band_t *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    gfx_point_t *k = b->kept;
    if (b->count > KEPT - 3) {
        b->kept = NULL;
        b->count = KEPT + 1;
        return;
    }
    if (!b->count || k[b->count - 1].x != x0 || k[b->count - 1].y != y0) {
        k[b->count++] = (gfx_point_t){BREAK, 0};
        k[b->count++] = (gfx_point_t){x0, y0};
    }
    k[b->count++] = (gfx_point_t){x1, y1};
}

static void to(pen_t *p, int32_t x, int32_t y)
{
    line(p->band, p->x, p->y, x, y);
    if (p->band->kept)
        keep(p->band, p->x, p->y, x, y);
    p->x = x;
    p->y = y;
}

static void finish(pen_t *p)
{
    to(p, p->x0, p->y0);
}

static void move(pen_t *p, int32_t x, int32_t y)
{
    finish(p);
    p->x = p->x0 = x;
    p->y = p->y0 = y;
}

/* Quadratic curve to x2 y2, cut into 1 to 16 lines by how much it bends. */
static void quad(pen_t *p, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    const band_t *b = p->band;
    int32_t x0 = p->x, y0 = p->y;
    /* Outside the band the curve adds the same as a straight line. A kept outline serves every
     * band. */
    if (!b->kept && (max(max(y0, y1), y2) <= b->top || min(min(y0, y1), y2) >= b->bottom ||
                     max(max(x0, x1), x2) <= b->left || min(min(x0, x1), x2) >= b->right)) {
        to(p, x2, y2);
        return;
    }
    int32_t ax = 2 * (x1 - x0), ay = 2 * (y1 - y0);
    int32_t bx = x0 - 2 * x1 + x2, by = y0 - 2 * y1 + y2;
    int32_t bend = (bx < 0 ? -bx : bx) + (by < 0 ? -by : by);
    int shift = 0;
    while (shift < 4 && (TOLERANCE * 4) << 2 * shift < bend)
        shift++;
    /* t is i / 2^shift in 1/16. */
    for (int i = 1; i < 1 << shift; i++) {
        int32_t t = i << (4 - shift);
        to(p, x0 + (ax * t * 16 + bx * t * t) / 256, y0 + (ay * t * 16 + by * t * t) / 256);
    }
    to(p, x2, y2);
}

/* sin of a quarter turn in 64 steps, in 1/32768. 130 bytes. */
static const uint16_t sine_q[65] = {
    0,     804,   1608,  2411,  3212,  4011,  4808,  5602,  6393,  7180,  7962,  8740,  9512,
    10279, 11039, 11793, 12540, 13279, 14010, 14733, 15447, 16151, 16846, 17531, 18205, 18868,
    19520, 20160, 20788, 21403, 22006, 22595, 23170, 23732, 24279, 24812, 25330, 25833, 26320,
    26791, 27246, 27684, 28106, 28511, 28899, 29269, 29622, 29957, 30274, 30572, 30853, 31114,
    31357, 31581, 31786, 31972, 32138, 32286, 32413, 32522, 32610, 32679, 32729, 32758, 32768,
};

/* atan(i / 64) in 1/65536 of a turn. 130 bytes. */
static const uint16_t atan_q[65] = {
    0,    163,  326,  489,  651,  813,  975,  1136, 1297, 1457, 1617, 1775, 1933, 2090,
    2246, 2401, 2555, 2708, 2860, 3010, 3159, 3307, 3453, 3599, 3742, 3884, 4025, 4164,
    4302, 4438, 4572, 4705, 4836, 4966, 5094, 5220, 5344, 5467, 5589, 5708, 5826, 5943,
    6058, 6171, 6282, 6392, 6500, 6607, 6712, 6815, 6917, 7018, 7117, 7214, 7310, 7405,
    7498, 7589, 7679, 7768, 7856, 7942, 8026, 8110, 8192,
};

/* Angles are in 1/65536 of a turn, clockwise from twelve o'clock. Results in 1/32768. */
static int32_t sine(uint32_t a)
{
    uint32_t q = a >> 14 & 3, f = a & 16383;
    if (q & 1)
        f = 16384 - f;
    uint32_t i = f >> 8;
    int32_t v = sine_q[i];
    if (i < 64)
        v += (int32_t)((sine_q[i + 1] - sine_q[i]) * (f & 255) >> 8);
    return q & 2 ? -v : v;
}

int32_t gfx_sine(uint32_t angle)
{
    return sine(angle);
}

/* The angle of the direction dx dy. */
static uint32_t angle(int64_t dx, int64_t dy)
{
    int64_t ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    while (ax >= LONG || ay >= LONG) {
        ax >>= 1;
        ay >>= 1;
    }
    int32_t lo = (int32_t)(ax < ay ? ax : ay), hi = (int32_t)(ax < ay ? ay : ax);
    if (!hi)
        return 0;
    int32_t r = (lo << 16) / hi, i = r >> 10;
    int32_t a = atan_q[i] + (i < 64 ? (atan_q[i + 1] - atan_q[i]) * (r & 1023) >> 10 : 0);
    if (ax > ay)
        a = 16384 - a;
    if (dy > 0)
        a = 32768 - a;
    return (uint32_t)(dx < 0 ? 65536 - a : a) & 65535;
}

static void polar(int32_t cx, int32_t cy, int32_t r, uint32_t a, int32_t *x, int32_t *y)
{
    *x = far(cx + ((int64_t)r * sine(a) >> 15));
    *y = far(cy - ((int64_t)r * sine(a + 16384) >> 15));
}

/* Lines along a circle from angle a, where the pen is, for `sweep`, either way round. The corners
 * between them lie a little outside, so that the lines enclose as much as the circle. */
static void arc(pen_t *p, int32_t cx, int32_t cy, int32_t r, uint32_t a, int32_t sweep)
{
    uint32_t turn = sweep < 0 ? (uint32_t)-sweep : (uint32_t)sweep;
    uint32_t steps = 4;
    while (steps < 1024 && (int64_t)steps * steps * 5 < r)
        steps *= 2;
    uint32_t n = (uint32_t)(((uint64_t)turn * steps + 65535) >> 16);
    if (!n)
        n = 1;
    int32_t half = (int32_t)(turn / n / 2);
    int32_t wide = r + (int32_t)((int64_t)r * (32768 - sine((uint32_t)half + 16384)) >> 15) * 2 / 3;
    for (uint32_t i = 1; i <= n; i++) {
        int32_t x, y;
        polar(cx, cy, i < n ? wide : r, a + (uint32_t)(sweep * (int32_t)i / (int32_t)n), &x, &y);
        to(p, x, y);
    }
}

typedef struct {
    const uint8_t *data;
    int32_t x, y, size;
} icon_job_t;

static void icon_outline(band_t *b, const void *shape)
{
    const icon_job_t *job = shape;
    const uint8_t *d = job->data;
    pen_t p = {b, 0, 0, 0, 0};
#define X(u) (job->x + ((u) * job->size >> 8))
#define Y(v) (job->y + ((v) * job->size >> 8))
    for (;;) {
        unsigned op = *d >> 6, n = *d++ & 63;
        if (op == GFX_PATH_END)
            break;
        if (op == GFX_PATH_MOVE) {
            move(&p, X(d[0]), Y(d[1]));
            d += 2;
        } else if (op == GFX_PATH_LINE) {
            for (; n; n--, d += 2)
                to(&p, X(d[0]), Y(d[1]));
        } else {
            for (; n; n--, d += 4)
                quad(&p, X(d[0]), Y(d[1]), X(d[2]), Y(d[3]));
        }
    }
#undef X
#undef Y
    finish(&p);
}

void gfx_icon(gfx_surface_t *s, const gfx_icon_t *icon, gfx_fx_t cx, gfx_fx_t cy, gfx_fx_t size,
              gfx_ink_t ink)
{
    if (size <= 0 || size > BIG)
        return;
    /* The bounds of the points, control points included, hold the whole outline. */
    unsigned u0 = 255, v0 = 255, u1 = 0, v1 = 0;
    for (const uint8_t *d = icon->data; *d >> 6 != GFX_PATH_END;) {
        unsigned n = (*d >> 6 == GFX_PATH_MOVE ? 1 : *d & 63) * (*d >> 6 == GFX_PATH_QUAD ? 2 : 1);
        for (d++; n; n--, d += 2) {
            u0 = d[0] < u0 ? d[0] : u0;
            u1 = d[0] > u1 ? d[0] : u1;
            v0 = d[1] < v0 ? d[1] : v0;
            v1 = d[1] > v1 ? d[1] : v1;
        }
    }
    int64_t x = (int64_t)cx - size / 2, y = (int64_t)cy - size / 2;
    int64_t x0 = x + (u0 * size >> 8), x1 = x + (u1 * size >> 8);
    int64_t y0 = y + (v0 * size >> 8), y1 = y + (v1 * size >> 8);
    const gfx_rect_t *c = &s->clip;
    if (u0 > u1 || x1 < c->x * 256 || y1 < c->y * 256 || x0 >= (c->x + c->w) * 256 ||
        y0 >= (c->y + c->h) * 256)
        return;
    icon_job_t job = {icon->data, (int32_t)x, (int32_t)y, size};
    fill(s, far(x0), far(y0), far(x1), far(y1), ink, icon_outline, &job);
}

typedef struct {
    const gfx_point_t *p;
    int n;
} polygon_job_t;

static void polygon_outline(band_t *b, const void *shape)
{
    const polygon_job_t *job = shape;
    int32_t x = far(job->p[0].x), y = far(job->p[0].y);
    pen_t p = {b, x, y, x, y};
    for (int i = 1; i < job->n; i++)
        to(&p, far(job->p[i].x), far(job->p[i].y));
    finish(&p);
}

static void bounds(const gfx_point_t *p, int n, int32_t grow, int32_t *b)
{
    b[0] = b[1] = INT32_MAX;
    b[2] = b[3] = INT32_MIN;
    for (int i = 0; i < n; i++) {
        b[0] = p[i].x < b[0] ? p[i].x : b[0];
        b[1] = p[i].y < b[1] ? p[i].y : b[1];
        b[2] = p[i].x > b[2] ? p[i].x : b[2];
        b[3] = p[i].y > b[3] ? p[i].y : b[3];
    }
    for (int i = 0; i < 4; i++)
        b[i] = far((int64_t)b[i] + (i < 2 ? -grow : grow));
}

void gfx_polygon(gfx_surface_t *s, const gfx_point_t *p, int n, gfx_ink_t ink)
{
    if (n < 3)
        return;
    int32_t b[4];
    bounds(p, n, 0, b);
    fill(s, b[0], b[1], b[2], b[3], ink, polygon_outline, &(polygon_job_t){p, n});
}

static uint32_t isqrt(uint64_t v)
{
    uint64_t root = 0, bit = 1ull << 62;
    while (bit > v)
        bit >>= 2;
    for (; bit; bit >>= 2) {
        if (v >= root + bit) {
            v -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
    }
    return (uint32_t)root;
}

typedef struct {
    int32_t x, y, r, width;
    int32_t start, sweep;
} ring_job_t;

static void circle_outline(band_t *b, const void *shape)
{
    const ring_job_t *job = shape;
    pen_t p = {b, job->x, job->y - job->r, job->x, job->y - job->r};
    arc(&p, job->x, job->y, job->r, 0, 65536);
}

void gfx_circle(gfx_surface_t *s, gfx_fx_t cx, gfx_fx_t cy, gfx_fx_t r, gfx_ink_t ink)
{
    if (r <= 0)
        return;
    r = min(r, BIG);
    fill(s, far((int64_t)cx - r), far((int64_t)cy - r), far((int64_t)cx + r),
         far((int64_t)cy + r), ink, circle_outline, &(ring_job_t){cx, cy, r, 0, 0, 0});
}

static void ring_outline(band_t *b, const void *shape)
{
    const ring_job_t *job = shape;
    int32_t half = job->width / 2, outer = job->r + half, inner = max(job->r - half, 0);
    uint32_t a = (uint32_t)job->start, z = a + (uint32_t)job->sweep;
    pen_t p = {b, 0, 0, 0, 0};
    polar(job->x, job->y, outer, a, &p.x, &p.y);
    p.x0 = p.x;
    p.y0 = p.y;
    if (job->sweep >= 65536) {
        arc(&p, job->x, job->y, outer, a, 65536);
        int32_t x, y;
        polar(job->x, job->y, inner, a, &x, &y);
        move(&p, x, y);
        arc(&p, job->x, job->y, inner, a, -65536);
        finish(&p);
        return;
    }
    int32_t ex, ey, sx, sy;
    polar(job->x, job->y, job->r, z, &ex, &ey);
    polar(job->x, job->y, job->r, a, &sx, &sy);
    /* When the round ends meet across the gap, the outline goes round both and the hole inside is
     * a second outline. They are joined where the ends cross. */
    uint32_t gap = (uint32_t)(65536 - job->sweep) / 2;
    int64_t apart = (int64_t)job->r * sine(gap) >> 15;
    int64_t along = (int64_t)job->r * sine(gap + 16384) >> 15;
    int64_t cross = -1;
    if (apart < half)
        cross = (int64_t)isqrt((uint64_t)((int64_t)half * half - apart * apart));
    if (cross >= 0 && along >= cross) {
        int32_t ox, oy, ix, iy;
        polar(job->x, job->y, (int32_t)(along + cross), z + gap, &ox, &oy);
        polar(job->x, job->y, (int32_t)(along - cross), z + gap, &ix, &iy);
        uint32_t end_out = angle(ox - ex, oy - ey), start_out = angle(ox - sx, oy - sy);
        uint32_t end_in = angle(ix - ex, iy - ey), start_in = angle(ix - sx, iy - sy);
        arc(&p, job->x, job->y, outer, a, job->sweep);
        arc(&p, ex, ey, half, z, (end_out - z) & 65535);
        arc(&p, sx, sy, half, start_out, (a - start_out) & 65535);
        move(&p, ix, iy);
        arc(&p, ex, ey, half, end_in, (z + 32768 - end_in) & 65535);
        arc(&p, job->x, job->y, inner, z, -job->sweep);
        arc(&p, sx, sy, half, a + 32768, (start_in - a - 32768) & 65535);
        finish(&p);
        return;
    }
    arc(&p, job->x, job->y, outer, a, job->sweep);
    arc(&p, ex, ey, half, z, 32768);
    arc(&p, job->x, job->y, inner, z, -job->sweep);
    arc(&p, sx, sy, half, a + 32768, 32768);
    finish(&p);
}

void gfx_arc(gfx_surface_t *s, gfx_fx_t cx, gfx_fx_t cy, gfx_fx_t r, gfx_fx_t width, int32_t start,
             int32_t sweep, gfx_ink_t ink)
{
    if (width <= 0 || r < 0)
        return;
    r = min(r, BIG);
    width = min(width, BIG);
    if (sweep < 0) {
        start = (int32_t)((uint32_t)start + (uint32_t)sweep);
        sweep = sweep < -65536 ? 65536 : -sweep;
    }
    int32_t reach = r + width / 2;
    fill(s, far((int64_t)cx - reach), far((int64_t)cy - reach), far((int64_t)cx + reach),
         far((int64_t)cy + reach), ink,
         ring_outline, &(ring_job_t){cx, cy, r, width, start, min(sweep, 65536)});
}

typedef struct {
    const gfx_point_t *p;
    int n;
    int32_t half;
} stroke_job_t;

/* One side of the stroke, walking the points forwards or backwards. The side is to the right of
 * the way it walks. Ends with the round cap at the last point. */
static void stroke_side(pen_t *pen, const stroke_job_t *job, int step, bool first)
{
    int i = step > 0 ? 0 : job->n - 1, end = step > 0 ? job->n : -1;
    int32_t half = job->half, x, y;
    gfx_point_t a = job->p[i];
    uint32_t prev = 0;
    int64_t prev_length = -1;
    for (i += step; i != end; i += step) {
        gfx_point_t c = job->p[i];
        if (c.x == a.x && c.y == a.y)
            continue;
        int64_t dx = (int64_t)c.x - a.x, dy = (int64_t)c.y - a.y;
        uint32_t dir = angle(dx, dy);
        int64_t length = (dx * sine(dir) - dy * sine(dir + 16384)) >> 15;
        if (prev_length < 0) {
            polar(a.x, a.y, half, dir + 16384, &x, &y);
            if (first)
                move(pen, x, y);
            else
                to(pen, x, y);
        } else {
            int32_t turn = (int16_t)(dir - prev);
            /* Inside the turn, the sides cross this far before and after the point. */
            int32_t cos_half = turn > 0 ? sine((uint32_t)(turn / 2 + 16384)) : 1;
            int32_t tan_half = turn > 0 ? sine((uint32_t)turn / 2) * 32768 / cos_half : 0;
            int64_t cut = (int64_t)half * tan_half >> 15;
            if (turn <= 0) {
                polar(a.x, a.y, half, prev + 16384, &x, &y);
                to(pen, x, y);
                arc(pen, a.x, a.y, half, prev + 16384, turn);
            } else if (cut <= prev_length && cut <= length) {
                polar(a.x, a.y, (int32_t)((int64_t)half * ((1 << 30) / cos_half) >> 15),
                      prev + 16384 + (uint32_t)turn / 2, &x, &y);
                to(pen, x, y);
            } else {
                /* Too short for that: going round the point keeps the winding. */
                polar(a.x, a.y, half, prev + 16384, &x, &y);
                to(pen, x, y);
                to(pen, far(a.x), far(a.y));
                polar(a.x, a.y, half, dir + 16384, &x, &y);
                to(pen, x, y);
            }
        }
        a = c;
        prev = dir;
        prev_length = length;
    }
    polar(a.x, a.y, half, prev + 16384, &x, &y);
    to(pen, x, y);
    arc(pen, a.x, a.y, half, prev + 16384, -32768);
}

static void stroke_outline(band_t *b, const void *shape)
{
    const stroke_job_t *job = shape;
    pen_t p = {b, job->p[0].x, job->p[0].y, job->p[0].x, job->p[0].y};
    stroke_side(&p, job, 1, true);
    stroke_side(&p, job, -1, false);
    finish(&p);
}

void gfx_polyline(gfx_surface_t *s, const gfx_point_t *p, int n, gfx_fx_t width, gfx_ink_t ink)
{
    if (n < 1 || width <= 0)
        return;
    int i = 1;
    while (i < n && p[i].x == p[0].x && p[i].y == p[0].y)
        i++;
    if (i == n) {
        gfx_circle(s, p[0].x, p[0].y, width / 2, ink);
        return;
    }
    int32_t b[4];
    int32_t half = min(width, BIG) / 2;
    bounds(p, n, half + 1, b);
    fill(s, b[0], b[1], b[2], b[3], ink, stroke_outline, &(stroke_job_t){p, n, half});
}
