/* The small picture, row by row. */
#include <string.h>

#include "decode.h"

enum { PART = 16 }; /* Of a pixel, each way. */

/* Where a sample starts on the canvas, in sixteenths of a pixel. */
static unsigned edge(uint32_t step, unsigned samples, unsigned at, unsigned pixels)
{
    return at >= samples ? pixels * PART : (unsigned)(at * step >> 16);
}

bool canvas_start(canvas_t *k, uint16_t *sum, int rows, int w, int h)
{
    *k = (canvas_t){.sum = sum, .w = (uint8_t)w, .h = (uint8_t)h, .rows = (uint8_t)rows};
    memset(sum, 0, (size_t)rows * (size_t)w * 3 * sizeof *sum);
    return w > 0 && h > 0 && w <= LARGE_W && h <= LARGE_H;
}

void canvas_plane(canvas_t *k, int c, int sw, int sh)
{
    k->sw[c] = (uint16_t)sw;
    k->sh[c] = (uint16_t)sh;
    k->step_x[c] = ((uint32_t)k->w * PART << 16) / (uint32_t)sw;
    k->step_y[c] = ((uint32_t)k->h * PART << 16) / (uint32_t)sh;
}

void canvas_add(canvas_t *k, int c, int x, int y, const uint8_t *samples, int n, int stride)
{
    if (x >= k->sw[c] || y >= k->sh[c])
        return;
    if (n > k->sw[c] - x)
        n = k->sw[c] - x;
    unsigned from = edge(k->step_y[c], k->sh[c], (unsigned)y, k->h);
    unsigned to = edge(k->step_y[c], k->sh[c], (unsigned)y + 1, k->h);
    unsigned first = edge(k->step_x[c], k->sw[c], (unsigned)x, k->w);
    for (unsigned d = from / PART; d * PART < to; d++) {
        unsigned end = (d + 1) * PART,
                 high = (to < end ? to : end) - (from > d * PART ? from : d * PART);
        if (d < k->next || d >= (unsigned)k->next + k->rows)
            continue; /* Only a broken picture gets here. */
        uint16_t *row = k->sum + d % k->rows * k->w * 3 + c;
        unsigned left = first;
        for (int i = 0; i < n; i++) {
            unsigned right = edge(k->step_x[c], k->sw[c], (unsigned)(x + i) + 1, k->w);
            unsigned value = samples[i * stride] * high;
            while (left < right) {
                unsigned pixel = left / PART, stop = (pixel + 1) * PART;
                if (stop > right)
                    stop = right;
                row[pixel * 3] = (uint16_t)(row[pixel * 3] + value * (stop - left));
                left = stop;
            }
        }
    }
}

int canvas_reach(const canvas_t *k, int c, int y)
{
    return (int)(edge(k->step_y[c], k->sh[c], (unsigned)y, k->h) / PART);
}

static int within(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

/* As gfx_rgb rounds, so that the ground of a drawing is the very paper of the page. `up` is 127 for
 * the nearest level. */
static uint16_t pixel(int r, int g, int b, int up)
{
    return (uint16_t)((within(r) * 31 + up) / 255 << 11 | (within(g) * 63 + up) / 255 << 5 |
                      (within(b) * 31 + up) / 255);
}

void canvas_write(canvas_t *k, int end, const picture_job_t *job)
{
    /* A photo has smooth skies, which the few levels of the screen would cut into bands. */
    static const uint8_t grain[4][4] = {{0, 4, 1, 5}, {6, 2, 7, 3}, {1, 5, 0, 4}, {7, 3, 6, 2}};
    for (; k->next < end && !k->failed; k->next++) {
        uint16_t *row = k->sum + k->next % k->rows * k->w * 3;
        for (int x = 0; x < k->w; x++) {
            int r = (row[3 * x] + 128) >> 8, g = (row[3 * x + 1] + 128) >> 8;
            int b = (row[3 * x + 2] + 128) >> 8;
            /* White that lost a level to the coding stays white. */
            if (k->grey || k->luma)
                r += (r - 128) >> 6;
            if (k->grey)
                g = b = r;
            if (k->luma) {
                int light = r, blue = g - 128, red = b - 128;
                r = light + ((91881 * red + 32768) >> 16);
                g = light - ((22554 * blue + 46802 * red + 32768) >> 16);
                b = light + ((116130 * blue + 32768) >> 16);
            }
            /* The pixels go over the sums, which are longer and already read. */
            row[x] = pixel(r, g, b, k->photo ? 16 + 32 * grain[k->next & 3][x & 3] : 127);
        }
        size_t bytes = k->w * sizeof *row;
        k->failed = !os_seek(job->out, job->to + k->next * (uint32_t)bytes) ||
                    !os_write(job->out, row, bytes);
        memset(row, 0, 3 * bytes);
    }
}
