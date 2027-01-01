/* Averaging a picture into a cover, row by row, and the smaller covers of the shelf.
 *
 * Every pixel of the picture adds to the one cover pixel it falls in, so a large picture is
 * averaged and never just sampled. Rows of the cover are written as soon as no later row of the
 * picture can reach them, so only a few of them are kept. */
#include <string.h>

#include "reader.h"

enum { SHRINK_ROWS_PER_STEP = 36 };

static uint16_t rgb565(unsigned r, unsigned g, unsigned b)
{
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}

/* The background of the app, under a picture that is fitted rather than cut. */
static uint16_t paper(void)
{
    return PICTURE_WHOLE ? 0 : rgb565(0x14, 0x12, 0x10);
}

const char *cover_name(int width)
{
    return width == COVER_W ? "cover" : width == 68 ? "cover2" : "cover3";
}

bool sink_start(sink_t *k, uint32_t *sum, uint16_t *hits, int rows, int sw, int sh, int dw, int dh,
                os_file_t *out)
{
    memset(k, 0, sizeof *k);
    if (sw <= 0 || sh <= 0 || sw > PICTURE_MAX || sh > PICTURE_MAX)
        return false;
    k->out = out;
    k->sum = sum;
    k->hits = hits;
    k->rows = (uint8_t)rows;
    k->sw = k->cw = (uint16_t)sw;
    k->sh = k->ch = (uint16_t)sh;
    k->dw = k->fw = (uint8_t)dw;
    k->dh = k->fh = (uint8_t)dh;
    /* Cut to the shape of the cover when that loses at most a fifth of the picture, otherwise
     * fit it whole between bars. */
    uint32_t wide = (uint32_t)sw * (uint32_t)dh, tall = (uint32_t)sh * (uint32_t)dw;
    if (PICTURE_WHOLE && sw <= dw && sh <= dh) {
        k->fw = (uint8_t)sw;
        k->fh = (uint8_t)sh;
        k->ox = (uint8_t)((dw - sw) / 2);
        k->oy = (uint8_t)((dh - sh) / 2);
    } else if (wide > tall) {
        uint32_t cw = (uint32_t)sh * (uint32_t)dw / (uint32_t)dh;
        if (!PICTURE_WHOLE && cw * 5 >= (uint32_t)sw * 4) {
            k->cw = (uint16_t)cw;
            k->x0 = (uint16_t)((uint32_t)sw - cw) / 2;
        } else {
            uint32_t fh = (uint32_t)dw * (uint32_t)sh / (uint32_t)sw;
            k->fh = (uint8_t)(fh ? fh : 1);
            k->oy = (uint8_t)((dh - k->fh) / 2);
        }
    } else if (wide < tall) {
        uint32_t ch = (uint32_t)sw * (uint32_t)dh / (uint32_t)dw;
        if (!PICTURE_WHOLE && ch * 5 >= (uint32_t)sh * 4) {
            k->ch = (uint16_t)ch;
            k->y0 = (uint16_t)((uint32_t)sh - ch) / 2;
        } else {
            uint32_t fw = (uint32_t)dh * (uint32_t)sw / (uint32_t)sh;
            k->fw = (uint8_t)(fw ? fw : 1);
            k->ox = (uint8_t)((dw - k->fw) / 2);
        }
    }
    if (k->cw < k->fw || k->ch < k->fh)
        return false;
    memset(sum, 0, (size_t)rows * dw * 3 * sizeof *sum);
    memset(hits, 0, (size_t)rows * dw * sizeof *hits);
    sink_rows_done(k, 0); /* The bars above a fitted picture. */
    return true;
}

void sink_add(sink_t *k, int x, int y, int r, int g, int b)
{
    unsigned sx = (unsigned)(x - k->x0), sy = (unsigned)(y - k->y0);
    if (sx >= k->cw || sy >= k->ch)
        return;
    unsigned dx = k->ox + sx * k->fw / k->cw, dy = k->oy + sy * k->fh / k->ch;
    if (dy < k->next || dy >= (unsigned)k->next + k->rows)
        return; /* Only a broken picture gets here. */
    unsigned i = (dy % k->rows) * k->dw + dx;
    if (k->hits[i] == UINT16_MAX)
        return;
    k->hits[i]++;
    k->sum[3 * i] += (uint32_t)r;
    k->sum[3 * i + 1] += (uint32_t)g;
    k->sum[3 * i + 2] += (uint32_t)b;
}

static void emit(sink_t *k)
{
    unsigned d = k->next, slot = d % k->rows;
    for (unsigned x = 0; x < k->dw; x++) {
        unsigned i = slot * k->dw + x, n = k->hits[i];
        k->line[x] = n ? rgb565((k->sum[3 * i] + n / 2) / n, (k->sum[3 * i + 1] + n / 2) / n,
                                (k->sum[3 * i + 2] + n / 2) / n)
                       : paper();
        k->hits[i] = 0;
        k->sum[3 * i] = k->sum[3 * i + 1] = k->sum[3 * i + 2] = 0;
    }
    if (k->out && !k->failed && !os_write(k->out, k->line, k->dw * sizeof *k->line))
        k->failed = true;
    k->next++;
}

void sink_rows_done(sink_t *k, int y)
{
    unsigned limit;
    if (y <= k->y0)
        limit = k->oy;
    else if ((unsigned)(y - k->y0) >= k->ch)
        limit = (unsigned)k->oy + k->fh;
    else
        limit = k->oy + (unsigned)(y - k->y0) * k->fh / k->ch;
    while (k->next < limit)
        emit(k);
}

bool sink_end(sink_t *k)
{
    while (k->next < k->dh)
        emit(k);
    return !k->failed;
}

/* --- The covers of the shelf --- */

bool shrink_start(shrink_t *p, os_file_t *file, os_file_t *out, int w, int h)
{
    p->file = file;
    p->y = 0;
    return sink_start(&p->sink, p->sum_, p->hits_, 1, COVER_W, COVER_H, w, h, out);
}

flow_t shrink_step(shrink_t *p)
{
    for (int i = 0; i < SHRINK_ROWS_PER_STEP && p->y < COVER_H; i++, p->y++) {
        if (os_read(p->file, p->row, sizeof p->row) != sizeof p->row)
            return FAILED;
        for (int x = 0; x < COVER_W; x++) {
            unsigned v = p->row[x], r = v >> 11, g = v >> 5 & 63, b = v & 31;
            sink_add(&p->sink, x, p->y, (int)(r << 3 | r >> 2), (int)(g << 2 | g >> 4),
                     (int)(b << 3 | b >> 2));
        }
        sink_rows_done(&p->sink, p->y + 1);
    }
    if (p->y < COVER_H)
        return p->sink.failed ? FAILED : GOES_ON;
    return sink_end(&p->sink) ? ENDED : FAILED;
}
