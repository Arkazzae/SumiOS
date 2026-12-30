#include "internal.h"

enum { FINE = 22, WHOLE = 1 << FINE, TO_WEIGHT = FINE - 8 };

void picture_sink_start(sink_t *s, const picture_view_t *v, uint32_t w, uint32_t h, int turn)
{
    /* How the axes of the file run on the screen. */
    bool swap = turn >= 5, flip_x = turn == 2 || turn == 3 || turn == 7 || turn == 8;
    bool flip_y = turn == 3 || turn == 4 || turn == 6 || turn == 7;
    int32_t step_x = swap ? PICTURE_W : 1, step_y = swap ? 1 : PICTURE_W;
    s->w = w;
    s->h = h;
    s->to_w = (uint32_t)(swap ? v->height : v->width);
    s->to_h = (uint32_t)(swap ? v->width : v->height);
    s->columns = swap ? v->h : v->w;
    s->rows = swap ? v->w : v->h;
    s->left = swap ? v->top : v->left;
    s->top = swap ? v->left : v->top;
    if (flip_x)
        s->left = (int32_t)s->to_w - s->columns - s->left;
    if (flip_y)
        s->top = (int32_t)s->to_h - s->rows - s->top;
    s->origin = v->y * PICTURE_W + v->x + (flip_x ? (s->columns - 1) * step_x : 0) +
                (flip_y ? (s->rows - 1) * step_y : 0);
    s->across = flip_x ? -step_x : step_x;
    s->down = flip_y ? -step_y : step_y;
    s->clear = v->clear;
    s->painted = false;
    s->ycc = s->grey = false;
}

static uint32_t share(uint32_t n, uint32_t to, uint32_t from, uint32_t most)
{
    uint64_t at = ((uint64_t)n * to + from - 1) / from;
    return at < most ? (uint32_t)at : most;
}

void picture_sink_needs(const sink_t *s, uint32_t *x0, uint32_t *x1, uint32_t *y0, uint32_t *y1)
{
    *x0 = (uint32_t)((uint64_t)s->left * s->w / s->to_w);
    *x1 = share((uint32_t)(s->left + s->columns), s->w, s->to_w, s->w);
    *y0 = (uint32_t)((uint64_t)s->top * s->h / s->to_h);
    *y1 = share((uint32_t)(s->top + s->rows), s->h, s->to_h, s->h);
}

void picture_sink_begin(sink_t *s, int channel, uint32_t first, uint32_t unit)
{
    int64_t at = (int64_t)(((uint64_t)first * unit * s->to_w << FINE) / s->w);
    s->feed[channel].at = (int32_t)(at - ((int64_t)s->left << FINE));
    s->feed[channel].step = (int32_t)(((uint64_t)unit * s->to_w << FINE) / s->w);
    s->feed[channel].sum = 0;
}

void picture_sink_feed(sink_t *s, int channel, const uint8_t *from, int stride, int count)
{
    int32_t at = s->feed[channel].at, step = s->feed[channel].step;
    uint32_t sum = s->feed[channel].sum;
    uint8_t *line = s->line[channel];
    for (; count > 0 && at < 0; count--, from += stride) {
        int32_t next = at + step;
        if (next > 0)
            break;
        at = next;
    }
    if (step == WHOLE && !(at & (WHOLE - 1))) {
        for (int x = at >> FINE; count > 0 && x < s->columns; count--, from += stride) {
            line[x++] = *from;
            at += WHOLE;
        }
        count = 0;
    }
    for (; count > 0; count--, from += stride) {
        uint32_t value = *from;
        int32_t next = at + step, a = (at < 0 ? 0 : at) >> TO_WEIGHT, b = next >> TO_WEIGHT;
        int x = a >> 8, end = b >> 8;
        if (x >= s->columns)
            break;
        at = next;
        if (x == end) {
            sum += value * (uint32_t)(b - a);
            continue;
        }
        line[x++] = (uint8_t)((sum + value * (uint32_t)(256 - (a & 255)) + 128) >> 8);
        for (; x < end && x < s->columns; x++)
            line[x] = (uint8_t)value;
        sum = value * (uint32_t)(b & 255);
    }
    s->feed[channel].at = at;
    s->feed[channel].sum = sum;
}

void picture_sink_end(sink_t *s, int channel)
{
    /* Rounding, or a source that ends early, may leave the last columns open. */
    int32_t at = s->feed[channel].at < 0 ? 0 : s->feed[channel].at;
    uint32_t part = (uint32_t)(at >> TO_WEIGHT & 255);
    int x = at >> FINE;
    uint8_t *line = s->line[channel];
    if (x < s->columns && part)
        line[x++] = (uint8_t)(s->feed[channel].sum / part);
    for (; x < s->columns; x++)
        line[x] = x ? line[x - 1] : 0;
}

static inline uint32_t cut(int32_t v)
{
    return v < 0 ? 0 : v > 255 ? 255 : (uint32_t)v;
}

static inline uint16_t colour(const sink_t *s, int32_t a, int32_t b, int32_t c)
{
    if (s->grey) {
        b = c = a;
    } else if (s->ycc) {
        int32_t cb = b - 128, cr = c - 128, y = a;
        a = (int32_t)cut(y + ((91881 * cr + 32768) >> 16));
        b = (int32_t)cut(y - ((22554 * cb + 46802 * cr + 32768) >> 16));
        c = (int32_t)cut(y + ((116130 * cb + 32768) >> 16));
    }
    return (uint16_t)((a >> 3) << 11 | (b >> 2) << 5 | c >> 3);
}

static void paint(sink_t *s)
{
    if (s->clear)
        memset(s->pixels, 0, PICTURE_W * PICTURE_H * sizeof *s->pixels);
    s->clear = false;
    s->painted = true;
}

static void emit(sink_t *s, int32_t row, bool whole)
{
    paint(s);
    uint16_t *to = s->pixels + s->origin + row * s->down;
    for (int x = 0; x < s->columns; x++, to += s->across)
        *to = whole ? colour(s, s->line[0][x], s->line[1][x], s->line[2][x])
                    : colour(s, (s->sum[0][x] + 128) >> 8, (s->sum[1][x] + 128) >> 8,
                             (s->sum[2][x] + 128) >> 8);
}

static int32_t weight_at(const sink_t *s, uint32_t y)
{
    int64_t at = (int64_t)(((uint64_t)y * s->to_h << 8) / s->h) - ((int64_t)s->top << 8);
    return at < 0 ? 0 : at > s->rows << 8 ? s->rows << 8 : (int32_t)at;
}

void picture_sink_down(sink_t *s, uint32_t y0, uint32_t y1)
{
    int32_t at = weight_at(s, y0), end = weight_at(s, y1 < s->h ? y1 : s->h);
    while (at < end) {
        int32_t row = at >> 8, part = 256 - (at & 255);
        if (part == 256 && end - at >= 256) {
            emit(s, row, true);
            at += 256;
            continue;
        }
        if (part > end - at)
            part = end - at;
        for (int c = 0; c < (s->grey ? 1 : 3); c++) {
            const uint8_t *line = s->line[c];
            uint16_t *sum = s->sum[c];
            if (at & 255)
                for (int x = 0; x < s->columns; x++)
                    sum[x] = (uint16_t)(sum[x] + line[x] * part);
            else
                for (int x = 0; x < s->columns; x++)
                    sum[x] = (uint16_t)(line[x] * part);
        }
        at += part;
        if (!(at & 255))
            emit(s, row, false);
    }
}

uint32_t picture_sink_column(const sink_t *s, int x)
{
    return (uint32_t)((uint64_t)(2 * (uint32_t)(s->left + x) + 1) * s->w / (2 * s->to_w));
}

uint32_t picture_sink_row(const sink_t *s, int y)
{
    return (uint32_t)((uint64_t)(2 * (uint32_t)(s->top + y) + 1) * s->h / (2 * s->to_h));
}

int32_t picture_sink_first(const sink_t *s, uint32_t y)
{
    int32_t row = (int32_t)((uint64_t)y * s->to_h / s->h) - s->top - 1;
    return row < 0 ? 0 : row;
}

void picture_sink_exact(sink_t *s, uint32_t y)
{
    for (int32_t row = picture_sink_first(s, y); row < s->rows; row++) {
        uint32_t middle = picture_sink_row(s, row);
        if (middle > y)
            break;
        if (middle == y)
            emit(s, row, true);
    }
}

void picture_sink_put(sink_t *s, int x, int y, const uint8_t rgb[3])
{
    paint(s);
    s->pixels[s->origin + x * s->across + y * s->down] = colour(s, rgb[0], rgb[1], rgb[2]);
}
