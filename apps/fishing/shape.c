#include "shape.h"

int64_t shape_div(int64_t a, int64_t b)
{
    return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b);
}

int32_t shape_sin(int32_t angle)
{
    int32_t a = angle & 65535, sign = 1;
    if (a >= 32768) {
        a -= 32768;
        sign = -1;
    }
    if (a > 16384)
        a = 32768 - a;
    /* The series of the sine, enough for a quarter turn. */
    int64_t x = (int64_t)a * 102944 / 65536, x2 = x * x / ONE, term = x, sum = x;
    for (int k = 2; k <= 6; k += 2) {
        term = -term * x2 / ((int64_t)k * (k + 1) * ONE);
        sum += term;
    }
    return sign * (int32_t)sum;
}

frame_t frame_at(gfx_fx_t x, gfx_fx_t y, int32_t size, int32_t turn)
{
    int32_t angle = (int32_t)((int64_t)turn * 65536 / 3600);
    return (frame_t){x, y, shape_sin(angle + 16384), shape_sin(angle), size, false};
}

int shape_dots(const tenth_t *p, int n, int32_t dx, dot_t *out)
{
    for (int i = 0; i < n; i++)
        out[i] = (dot_t){p[i].x * 100 - dx * 1000, p[i].y * 100};
    return n;
}

static int32_t catmull(int32_t a, int32_t b, int32_t c, int32_t d, int j, int steps)
{
    int64_t t = steps, sum = 2 * (int64_t)b * t * t * t + (int64_t)(c - a) * j * t * t +
                             (int64_t)(2 * a - 5 * b + 4 * c - d) * j * j * t +
                             (int64_t)(3 * b - a - 3 * c + d) * j * j * j;
    return (int32_t)shape_div(sum, 2 * t * t * t);
}

int shape_smooth(const dot_t *p, int n, bool closed, int steps, dot_t *out)
{
    int count = 0, segments = closed ? n : n - 1;
    for (int i = 0; i < segments && count + steps < SHAPE_MAX; i++) {
        dot_t q[4];
        for (int k = 0; k < 4; k++) {
            int at = i + k - 1;
            q[k] = p[closed ? (at + n) % n : at < 0 ? 0 : at >= n ? n - 1 : at];
        }
        for (int j = 0; j < steps; j++)
            out[count++] = (dot_t){catmull(q[0].x, q[1].x, q[2].x, q[3].x, j, steps),
                                   catmull(q[0].y, q[1].y, q[2].y, q[3].y, j, steps)};
    }
    if (!closed)
        out[count++] = p[n - 1];
    return count;
}

gfx_point_t shape_point(const frame_t *f, dot_t d)
{
    int64_t u = f->flip ? -d.x : d.x, v = d.y, whole = (int64_t)ONE * 100 * 1000;
    return (gfx_point_t){f->x + (gfx_fx_t)shape_div((u * f->cos - v * f->sin) * f->size, whole),
                         f->y + (gfx_fx_t)shape_div((u * f->sin + v * f->cos) * f->size, whole)};
}

gfx_fx_t shape_length(const frame_t *f, int32_t milli)
{
    return (gfx_fx_t)shape_div((int64_t)milli * f->size, 100 * 1000);
}

static int points(const frame_t *f, const dot_t *d, int n, gfx_point_t *out)
{
    n = n < SHAPE_MAX ? n : SHAPE_MAX;
    for (int i = 0; i < n; i++)
        out[i] = shape_point(f, d[i]);
    return n;
}

void shape_fill(gfx_surface_t *s, const frame_t *f, const dot_t *d, int n, gfx_ink_t ink)
{
    gfx_point_t p[SHAPE_MAX];
    gfx_polygon(s, p, points(f, d, n, p), ink);
}

void shape_line(gfx_surface_t *s, const frame_t *f, const dot_t *d, int n, gfx_fx_t width,
                gfx_ink_t ink)
{
    gfx_point_t p[SHAPE_MAX];
    gfx_polyline(s, p, points(f, d, n, p), width, ink);
}
