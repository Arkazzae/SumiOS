/* Drawings and logos of a page, after the PNG specification (W3C, second edition): grey, colours or
 * a palette, with 1 to 16 bits a sample, not interlaced. What is clear shows the paper of the page.
 *
 * The chunks are taken apart while the file arrives. What is stored is a header of our own and the
 * zlib stream of the pixels in one piece, which the inflate of the Reader's ZIP reads like any
 * other. A row is unfiltered in place over the one before it, so only one row is kept. */
#include <string.h>

#include "decode.h"

enum { SIGNATURE, HEAD, DATA, CRC };
enum { BYTES_PER_STEP = 8192, RUN = 32 };
enum { GREY = 0, RGB = 2, PALETTE = 3, GREY_ALPHA = 4, RGB_ALPHA = 6 };

static const uint8_t signature[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static bool is(const drawing_take_t *t, const char *type)
{
    return !memcmp(t->type, type, 4);
}

static uint8_t over(int c, int alpha, int channel, uint16_t paper)
{
    int under = channel == 1 ? ((paper >> 5 & 63) * 255 + 31) / 63
                             : ((paper >> (channel ? 0 : 11) & 31) * 255 + 15) / 31;
    return (uint8_t)((c * alpha + under * (255 - alpha) + 127) / 255);
}

static int channels(int colour)
{
    static const uint8_t count[7] = {1, 0, 3, 1, 2, 0, 4};
    return colour > 6 ? 0 : count[colour];
}

static uint32_t row_bytes(const drawing_head_t *h)
{
    return ((uint32_t)h->width * (uint32_t)channels(h->colour) * h->depth + 7) / 8;
}

static bool usable(const drawing_head_t *h)
{
    bool small = h->depth == 1 || h->depth == 2 || h->depth == 4;
    bool depth = h->depth == 8 || (small && (h->colour == GREY || h->colour == PALETTE)) ||
                 (h->depth == 16 && h->colour != PALETTE);
    return depth && channels(h->colour) && h->width && h->height && h->width <= PICTURE_MAX &&
           h->height <= PICTURE_MAX && row_bytes(h) <= PNG_ROW_MAX && h->colours <= 256;
}

static bool header(drawing_take_t *t)
{
    uint32_t w = be32(t->header), h = be32(t->header + 4);
    const uint8_t *b = t->header + 8;
    if (w > PICTURE_MAX || h > PICTURE_MAX || b[2] || b[3] || b[4])
        return false;
    t->head.width = (uint16_t)w;
    t->head.height = (uint16_t)h;
    t->head.depth = b[0];
    t->head.colour = b[1];
    return usable(&t->head);
}

/* In front of the first pixels, when the palette is complete. */
static bool begin(drawing_take_t *t, os_file_t *out)
{
    drawing_head_t *h = &t->head;
    if (!h->width || (h->colour == PALETTE && !h->colours))
        return false;
    t->started = true;
    t->card = !os_write(out, h, sizeof *h) || !os_write(out, t->palette, sizeof t->palette) ||
              !os_write(out, t->clear, sizeof t->clear);
    t->size = sizeof *h + sizeof t->palette + sizeof t->clear;
    return !t->card;
}

bool drawing_take(drawing_take_t *t, const uint8_t *data, size_t n, os_file_t *out)
{
    for (size_t i = 0; i < n && !t->ended;) {
        switch (t->stage) {
        case SIGNATURE:
            if (data[i++] != signature[t->count++])
                return false;
            if (t->count == sizeof signature) {
                t->stage = HEAD;
                t->count = 0;
            }
            break;
        case HEAD: {
            uint8_t b = data[i++];
            if (t->count < 4)
                t->left = t->left << 8 | b;
            else
                t->type[t->count - 4] = b;
            if (++t->count < 8)
                break;
            t->count = 0;
            t->got = 0;
            /* The header comes first, once, with 13 bytes. */
            if (t->left > INT32_MAX || is(t, "IHDR") == (t->head.width != 0) ||
                (is(t, "IHDR") && t->left != sizeof t->header))
                return false;
            if (is(t, "IDAT") && !t->started && !begin(t, out))
                return false;
            t->stage = t->left ? DATA : CRC;
            break;
        }
        case DATA: {
            size_t m = n - i < t->left ? n - i : t->left;
            if (is(t, "IHDR")) {
                memcpy(t->header + t->got, data + i, m);
            } else if (is(t, "PLTE") && !t->started && t->got + m <= sizeof t->palette) {
                memcpy((uint8_t *)t->palette + t->got, data + i, m);
                t->head.colours = (uint16_t)((t->got + m) / 3);
            } else if (is(t, "tRNS") && t->head.colour == PALETTE &&
                       t->got + m <= sizeof t->clear) {
                for (size_t k = 0; k < m; k++)
                    t->clear[t->got + k] = (uint8_t)(255 - data[i + k]);
            } else if (is(t, "IDAT")) {
                t->size += (uint32_t)m;
                if (!os_write(out, data + i, m))
                    return t->card = true, false;
            }
            t->got += (uint32_t)m;
            t->left -= (uint32_t)m;
            i += m;
            if (!t->left)
                t->stage = CRC;
            break;
        }
        case CRC:
            i++;
            if (++t->count < 4)
                break;
            t->count = 0;
            t->stage = HEAD;
            if (is(t, "IHDR") && !header(t))
                return false;
            t->ended = is(t, "IEND");
            break;
        }
    }
    return true;
}

bool drawing_start(drawing_t *p, picture_job_t *job)
{
    uint8_t zlib[2], *clear = p->row; /* The row is free until the first pixels. */
    enum { CLEAR = sizeof p->palette / 3 };
    const uint32_t skip = sizeof p->head + sizeof p->palette + CLEAR + sizeof zlib;
    memset(p, 0, offsetof(drawing_t, z));
    p->job = job;
    if (job->size < skip || !os_seek(job->in, job->from) ||
        os_read(job->in, &p->head, sizeof p->head) != sizeof p->head || !usable(&p->head) ||
        os_read(job->in, p->palette, sizeof p->palette) != sizeof p->palette ||
        os_read(job->in, clear, CLEAR) != CLEAR ||
        os_read(job->in, zlib, sizeof zlib) != sizeof zlib)
        return false;
    /* The first row is unfiltered over an empty one, and without a palette it may be longer. */
    if (p->head.colour != PALETTE)
        memset(p->palette, 0, sizeof p->palette);
    else
        for (int i = 0; i < CLEAR; i++)
            for (int c = 0; c < 3; c++)
                p->palette[i][c] = over(p->palette[i][c], 255 - clear[i], c, job->paper);
    memset(clear, 0, CLEAR);
    /* Deflate with a window of at most 32 KB, a correct check, no dictionary. */
    if ((zlib[0] & 15) != 8 || zlib[0] >> 4 > 7 || (zlib[0] << 8 | zlib[1]) % 31 || zlib[1] & 0x20)
        return false;
    inflate_start(&p->z, job->in, job->from + skip, job->size - skip, 8);
    /* The pixels are written to the same file, so each read has to find its place again. */
    input_shared(&p->z.in, job->in, job->from + skip, job->size - skip);
    p->row_bytes = row_bytes(&p->head);
    p->step = (uint8_t)((channels(p->head.colour) * p->head.depth + 7) / 8);
    int w = p->head.width, h = p->head.height;
    picture_fit(&w, &h, job->w, job->h);
    if (!canvas_start(&p->canvas, p->sum, DRAWING_ROWS, w, h))
        return false;
    for (int c = 0; c < 3; c++)
        canvas_plane(&p->canvas, c, p->head.width, p->head.height);
    job->w = p->canvas.w;
    job->h = p->canvas.h;
    return true;
}

static uint8_t paeth(int a, int b, int c)
{
    int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p,
        pc = p > c ? p - c : c - p;
    return (uint8_t)(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

/* One pixel over the paper. */
static void colour_at(const drawing_t *p, int x, uint8_t *out)
{
    const drawing_head_t *h = &p->head;
    int count = channels(h->colour), wide = h->depth / 8;
    if (h->depth < 8) {
        int bit = x * h->depth, most = (1 << h->depth) - 1;
        int v = p->row[bit / 8] >> (8 - h->depth - bit % 8) & most;
        if (h->colour == PALETTE)
            memcpy(out, p->palette[v], 3);
        else
            memset(out, v * 255 / most, 3);
        return;
    }
    /* Of 16 bits the first 8 say enough. */
    const uint8_t *s = p->row + x * count * wide;
    if (h->colour == PALETTE) {
        memcpy(out, p->palette[*s], 3);
        return;
    }
    int alpha = count % 2 ? 255 : s[(count - 1) * wide];
    for (int c = 0; c < 3; c++) {
        uint8_t v = s[count > 2 ? c * wide : 0];
        out[c] = alpha == 255 ? v : over(v, alpha, c, p->job->paper);
    }
}

static void add_row(drawing_t *p)
{
    const drawing_head_t *h = &p->head;
    if (h->depth == 8 && h->colour == RGB) {
        for (int c = 0; c < 3; c++)
            canvas_add(&p->canvas, c, 0, (int)p->y, p->row + c, h->width, 3);
    } else
        for (int x = 0; x < h->width; x += RUN) {
            uint8_t run[RUN][3];
            int n = h->width - x < RUN ? h->width - x : RUN;
            for (int i = 0; i < n; i++)
                colour_at(p, x + i, run[i]);
            for (int c = 0; c < 3; c++)
                canvas_add(&p->canvas, c, x, (int)p->y, run[0] + c, n, 3);
        }
    canvas_write(&p->canvas, canvas_reach(&p->canvas, 0, (int)p->y + 1), p->job);
}

flow_t drawing_step(drawing_t *p)
{
    flow_t f = inflate_run(&p->z, BYTES_PER_STEP);
    unsigned step = p->step;
    while (p->fed != p->z.made && p->y < p->head.height) {
        uint8_t b = p->z.window[p->fed & (WINDOW - 1)];
        p->fed++;
        if (!p->at) {
            if (b > 4)
                return FAILED;
            p->filter = b;
            p->at = 1;
            continue;
        }
        unsigned i = p->at - 1;
        int up = p->row[i], left = i >= step ? p->row[i - step] : 0;
        int corner = i >= step ? p->keep[i % step] : 0;
        p->keep[i % step] = (uint8_t)up;
        switch (p->filter) {
        case 1:
            b = (uint8_t)(b + left);
            break;
        case 2:
            b = (uint8_t)(b + up);
            break;
        case 3:
            b = (uint8_t)(b + (left + up) / 2);
            break;
        case 4:
            b = (uint8_t)(b + paeth(left, up, corner));
            break;
        }
        p->row[i] = b;
        if (++p->at <= p->row_bytes)
            continue;
        add_row(p);
        if (p->canvas.failed)
            return FAILED;
        p->at = 0;
        p->y++;
    }
    if (p->y == p->head.height)
        return ENDED;
    return f == GOES_ON ? GOES_ON : FAILED;
}
