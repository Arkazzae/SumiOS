#include "gfx/shape.h"

#include <string.h>

#include "gfx/span.h"
#include "rows.h"

/* Positions are in 1/256 px (gfx_fx_t). Areas are in 1/65536 px², so a fully covered pixel is
 * 65536. */

/* The corner of the design kit: 24 straight pieces between points of the superellipse, spaced
 * evenly in angle. Point j lies corner_u[j] from the side and corner_u[24 - j] from the end of the
 * curve, in 1/32768 of the curve's extent. 50 bytes. */
static const uint16_t corner_u[25] = {
    0,     53,    210,   473,   841,   1312,  1888,  2567,  3349,  4234,  5220,  6308,  7497,
    8788,  10181, 11677, 13279, 14991, 16819, 18773, 20872, 23143, 25647, 28526, 32768,
};

/* |dy / dx| of the piece from point j to point j + 1, in 1/65536. By symmetry its |dx / dy| is
 * corner_slope[23 - j]. 96 bytes. */
static const int32_t corner_slope[24] = {
    5245353, 1201772, 623963, 404435, 292060, 222322, 176436, 143475,
    118631,  99434,   83908,  71158,  60358,  51187,  43194,  36204,
    29935,   24343,   19319,  14706,  10620,  6883,   3574,   819,
};

/* Far enough to be off any surface and close enough that nothing below overflows. */
#define LIMIT GFX_FX(16384)
#define RADIUS_MAX GFX_FX(128)

typedef struct {
    gfx_fx_t x0, y0, x1, y1;
    gfx_fx_t e; /* How far the curve reaches along each side. 0 for square corners. */
} box_t;

static inline int32_t min(int32_t a, int32_t b)
{
    return a < b ? a : b;
}

static inline int32_t max(int32_t a, int32_t b)
{
    return a > b ? a : b;
}

static inline int32_t clamp64(int64_t v)
{
    return (int32_t)(v < -LIMIT ? -LIMIT : v > LIMIT ? LIMIT : v);
}

static bool make_box(int64_t x, int64_t y, int64_t w, int64_t h, gfx_fx_t radius, box_t *b)
{
    if (w <= 0 || h <= 0)
        return false;
    *b = (box_t){clamp64(x), clamp64(y), clamp64(x + w), clamp64(y + h), 0};
    if (b->x0 >= b->x1 || b->y0 >= b->y1)
        return false;
    /* The kit draws square corners below a radius of 0.3 px. */
    int64_t half = (w < h ? w : h) / 2;
    int32_t e = min(max(radius, 0), RADIUS_MAX) * 32 / 25;
    e = e < half ? e : (int32_t)half;
    b->e = e * 25 > 77 * 32 ? e : 0;
    return true;
}

/* Adds a straight piece of the boundary, `h` high from xl to xr, to the differences of coverage
 * in `acc`. Summed from the left, acc gives the area of each cell to the right of the boundary.
 * `k` is |dy / dx| in 1/65536 and is only needed when the piece crosses cells. */
static void edge(int32_t *acc, int32_t xl, int32_t xr, int32_t h, int32_t k)
{
    int c0 = xl >> 8, c1 = (xr - 1) >> 8;
    int32_t total = h * 256;
    if (c1 <= c0) {
        int32_t a = h * ((c0 + 1) * 512 - xl - xr) >> 1;
        acc[c0] += a;
        acc[c0 + 1] += total - a;
        return;
    }
    int32_t t0 = (c0 + 1) * 256 - xl, t1 = xr - c1 * 256;
    int32_t prev = (k * t0 >> 8) * t0 >> 9;
    acc[c0] += prev;
    for (int c = c0 + 1; c < c1; c++) {
        int32_t area = k * (t0 + (c - c0 - 1) * 256 + 128) >> 8;
        acc[c] += area - prev;
        prev = area;
    }
    int32_t last = (k * t1 >> 8) * t1 >> 9;
    acc[c1] += total - last - prev;
    acc[c1 + 1] += last;
}

static inline int32_t depth(int32_t e, int j)
{
    return e * corner_u[24 - j] >> 15;
}

/* The piece of the curve that holds depth q, measured from the end of the curve. */
static int piece(int32_t e, int32_t q)
{
    int lo = 0, hi = 23;
    while (lo < hi) {
        int mid = (lo + hi + 1) >> 1;
        if (depth(e, mid) >= q)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

/* How far from the side piece j is at depth s. */
static inline int32_t reach(int32_t e, int j, int32_t s)
{
    return (e * corner_u[j] >> 15) + ((depth(e, j) - s) * corner_slope[23 - j] >> 16);
}

/* Adds the part of a corner curve from depth p to depth q, where piece j holds q, with the side at
 * x. Returns the largest x reached. */
static int32_t curve(int32_t *acc, int32_t x, int32_t e, int32_t p, int32_t q, int j)
{
    int32_t xr = x;
    for (; j < 24; j++) {
        int32_t deep = depth(e, j), shallow = depth(e, j + 1);
        if (deep <= p)
            break;
        int32_t s0 = min(deep, q), s1 = max(shallow, p);
        if (s0 <= s1)
            continue;
        xr = x + reach(e, j, s1);
        edge(acc, x + reach(e, j, s0), xr, s0 - s1, corner_slope[j]);
    }
    return xr;
}

/* What the left and the right side of a band of rows are made of: the part of the top and of the
 * bottom curve, from depth p to q, and a straight piece. */
typedef struct {
    int32_t p[2], q[2];
    int j[2];
    int32_t straight;
    int32_t near, far; /* How close to the side and how far from it the boundary is. */
} rows_part_t;

static void part(rows_part_t *k, int i, int32_t e, int32_t p, int32_t q)
{
    k->p[i] = p;
    k->q[i] = q;
    k->j[i] = piece(e, q);
    k->near = min(k->near, reach(e, k->j[i], q));
    /* Rows are thin, so the piece that holds p is found by stepping from the one that holds q. */
    int j = k->j[i];
    while (j < 23 && depth(e, j + 1) >= p)
        j++;
    k->far = max(k->far, reach(e, j, p));
}

/* One side, turned so that the inside is to the right of x, which is 0 to 255. On return acc[i]
 * holds the coverage of cell *first + i, for as many cells as the function returns. */
static int side(int32_t *acc, int32_t x, const rows_part_t *k, int32_t e, int *first)
{
    *first = (x + k->near) >> 8;
    x -= *first * 256;
    /* Pieces of the curve meet only to within rounding, so a little more is cleared. */
    for (int i = ((x + k->far + 383) >> 8) + 1; i >= 0; i--)
        acc[i] = 0;
    int32_t xr = x;
    for (int i = 0; i < 2; i++)
        if (k->q[i] > k->p[i])
            xr = max(xr, curve(acc, x, e, k->p[i], k->q[i], k->j[i]));
    if (k->straight)
        edge(acc, x, x, k->straight, 0);
    int n = (xr + 255) >> 8;
    for (int i = 1; i < n; i++)
        acc[i] += acc[i - 1];
    return n;
}

static inline uint8_t cover(int32_t area)
{
    return (uint8_t)((area * 255 + 32768) >> 16);
}

static void set(gfx_span_t *out, int x0, int solid0, int solid1, int x1, uint8_t fill)
{
    out->x0 = (int16_t)x0;
    out->solid0 = (int16_t)solid0;
    out->solid1 = (int16_t)solid1;
    out->x1 = (int16_t)x1;
    out->fill = fill;
}

static void span(const box_t *b, int y, gfx_span_t *out)
{
    if (y < (b->y0 >> 8) || y > (b->y1 - 1) >> 8) {
        set(out, 0, 0, 0, 0, 0);
        return;
    }
    int32_t top = max(y * 256, b->y0), bottom = min(y * 256 + 256, b->y1);
    int32_t full = (bottom - top) * 256, e = b->e;
    int lx = b->x0 >> 8, rx = (b->x1 + 255) >> 8;
    int32_t lf = b->x0 - lx * 256, rf = rx * 256 - b->x1;
    /* A row no corner reaches: each side covers at most one pixel in part. */
    if (top >= b->y0 + e && bottom <= b->y1 - e && lx + (lf > 0) <= rx - (rf > 0)) {
        set(out, lx, lx + (lf > 0), rx - (rf > 0), rx, cover(full));
        if (lf)
            out->left[0] = cover((256 - lf) * (bottom - top));
        if (rf)
            out->right[0] = cover((256 - rf) * (bottom - top));
        return;
    }
    int32_t l[GFX_EDGE_MAX + 2], right[GFX_EDGE_MAX + 2], *r = right;
    rows_part_t k = {.near = INT32_MAX};
    if (top < b->y0 + e)
        part(&k, 0, e, top - b->y0, min(bottom - b->y0, e));
    if (bottom > b->y1 - e)
        part(&k, 1, e, b->y1 - bottom, min(b->y1 - top, e));
    k.straight = max(min(bottom, b->y1 - e) - max(top, b->y0 + e), 0);
    if (k.straight)
        k.near = 0;
    int ls, rs;
    int lw = side(l, lf, &k, e, &ls), rw = lw;
    /* Often both sides lie the same way on the pixels, and then they are the same. */
    if (lf == rf) {
        r = l;
        rs = ls;
    } else {
        rw = side(r, rf, &k, e, &rs);
    }
    lx += ls;
    rx -= rs;
    if (lx + lw <= rx - rw) {
        set(out, lx, lx + lw, rx - rw, rx, cover(full));
        for (int i = 0; i < lw; i++)
            out->left[i] = cover(l[i]);
        for (int i = 0; i < rw; i++)
            out->right[i] = cover(r[rw - 1 - i]);
        return;
    }
    /* Both sides fall into the same pixels: the area between them is what each leaves of the
     * other. */
    int mid = lx + (rx - lx) / 2;
    set(out, lx, mid, mid, rx, cover(full));
    for (int c = lx; c < rx; c++) {
        int32_t from_left = c - lx < lw ? l[c - lx] : full;
        int32_t from_right = rx - 1 - c < rw ? r[rx - 1 - c] : full;
        uint8_t v = cover(max(from_left + from_right - full, 0));
        if (c < mid)
            out->left[c - lx] = v;
        else
            out->right[c - mid] = v;
    }
}

void gfx_round_span(const gfx_round_t *r, int y, gfx_span_t *out)
{
    /* The streamer asks for every column, and most miss the shape. */
    int64_t top = (int64_t)y * 256;
    box_t b;
    if (top < (int64_t)r->y + r->h && top + 256 > r->y &&
        make_box(r->x, r->y, r->w, r->h, r->radius, &b))
        span(&b, y, out);
    else
        set(out, 0, 0, 0, 0, 0);
}

/* Draws `n` rows from y that all have the same span. */
typedef void rows_fn(gfx_surface_t *s, int y, int n, const gfx_span_t *sp, const void *job);

/* Draws every row of the box inside the clip. Rows that no corner reaches all look the same, so
 * they are drawn together. When the box starts and ends at the same fraction of a pixel, each row
 * of the bottom corners is the mirror image of one at the top, so it is the same span. */
static void rows(gfx_surface_t *s, const box_t *b, rows_fn *draw, const void *job)
{
    int y0 = max(b->y0 >> 8, s->clip.y), y1 = min((b->y1 + 255) >> 8, s->clip.y + s->clip.h);
    int same0 = (b->y0 + b->e + 255) >> 8, same1 = (b->y1 - b->e) >> 8;
    bool mirror = !((b->y0 + b->y1) & 255);
    int turn = ((b->y0 + b->y1) >> 8) - 1; /* A row and its mirror image add up to this. */
    gfx_span_t sp;
    int from = max(same0, y0), to = min(same1, y1);
    if (from < to) {
        span(b, same0, &sp);
        draw(s, from, to - from, &sp, job);
    }
    for (int y = y0; y < y1; y++) {
        int z = turn - y;
        if (y >= same0 && y < same1) {
            y = to - 1; /* Drawn above. */
        } else if (!mirror || z >= y || z < y0) {
            span(b, y, &sp);
            draw(s, y, 1, &sp, job);
            if (mirror && z > y && z < y1)
                draw(s, z, 1, &sp, job);
        }
    }
}

static void round_rows(gfx_surface_t *s, int y, int n, const gfx_span_t *sp, const void *job)
{
    gfx_ink_t ink = *(const gfx_ink_t *)job, run = ink;
    if (sp->fill < 255)
        run.alpha = (uint8_t)((ink.alpha * sp->fill + 127) / 255);
    if (n == 1) { /* Cheaper than gfx_blend_rows for one row. */
        gfx_blend_row(s, sp->x0, y, sp->solid0 - sp->x0, sp->left, ink);
        gfx_blend_row(s, sp->solid0, y, sp->solid1 - sp->solid0, NULL, run);
        gfx_blend_row(s, sp->solid1, y, sp->x1 - sp->solid1, sp->right, ink);
        return;
    }
    gfx_blend_rows(s, sp->x0, y, sp->solid0 - sp->x0, n, sp->left, ink);
    gfx_blend_rows(s, sp->solid0, y, sp->solid1 - sp->solid0, n, NULL, run);
    gfx_blend_rows(s, sp->solid1, y, sp->x1 - sp->solid1, n, sp->right, ink);
}

void gfx_round(gfx_surface_t *s, const gfx_round_t *r, gfx_ink_t ink)
{
    box_t b;
    if (make_box(r->x, r->y, r->w, r->h, r->radius, &b))
        rows(s, &b, round_rows, &ink);
}

void gfx_rect(gfx_surface_t *s, int x, int y, int w, int h, gfx_ink_t ink)
{
    const gfx_rect_t *c = &s->clip;
    int64_t x1 = (int64_t)x + w, y1 = (int64_t)y + h;
    int x0 = max(x, c->x), y0 = max(y, c->y);
    x1 = x1 < c->x + c->w ? x1 : c->x + c->w;
    y1 = y1 < c->y + c->h ? y1 : c->y + c->h;
    if (x0 < x1 && y0 < y1)
        gfx_blend_rows(s, x0, y0, (int)(x1 - x0), (int)(y1 - y0), NULL, ink);
}

typedef struct {
    const gfx_image_t *im;
    int x, y;
} image_job_t;

static void image_row(gfx_surface_t *s, int row, const gfx_span_t *sp, const image_job_t *j)
{
    const uint16_t *src = j->im->pixels + (row - j->y) * j->im->stride;
    for (int c = sp->x0; c < sp->solid0; c++)
        gfx_blend_row(s, c, row, 1, &sp->left[c - sp->x0], (gfx_ink_t){src[c - j->x], 255});
    for (int c = sp->solid1; c < sp->x1; c++)
        gfx_blend_row(s, c, row, 1, &sp->right[c - sp->solid1], (gfx_ink_t){src[c - j->x], 255});
    int c0 = max(sp->solid0, s->clip.x), c1 = min(sp->solid1, s->clip.x + s->clip.w);
    if (c0 >= c1)
        return;
    uint16_t *dst = (uint16_t *)(void *)((uint8_t *)s->pixels + (size_t)row * s->stride);
    memcpy(dst + c0, src + (c0 - j->x), (size_t)(c1 - c0) * sizeof *dst);
    s->dirty_x0 = (int16_t)min(s->dirty_x0, c0);
    s->dirty_x1 = (int16_t)max(s->dirty_x1, c1);
}

static void image_rows(gfx_surface_t *s, int y, int n, const gfx_span_t *sp, const void *job)
{
    for (; n > 0; n--, y++)
        image_row(s, y, sp, job);
}

void gfx_image(gfx_surface_t *s, const gfx_image_t *im, int x, int y, gfx_fx_t radius)
{
    box_t b;
    if (s->format == GFX_RGB565 &&
        make_box((int64_t)x * 256, (int64_t)y * 256, im->w * 256, im->h * 256, radius, &b))
        rows(s, &b, image_rows, &(image_job_t){im, x, y});
}
