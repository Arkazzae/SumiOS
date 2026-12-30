/* PNG, all colour types and depths. Sixteen bits are cut to eight. The checksums are not checked.
 *
 * The rows before the filter live in the ring of inflate, and one row after it beside that, so a
 * picture needs 32 KB and the bytes of one row. Interlaced ones show the nearest pixel, without a
 * mean of those around it. */
#include "inflate.h"

enum { BUFFER = 4096, BURST = 2048, SPAN = 64, EMPTY = 100 };

typedef struct {
    inflate_t z;
    pieces_t in;
    uint32_t data;  /* Where the first IDAT begins, at its length. */
    uint32_t chunk; /* Bytes of the current one still to come. */
    uint8_t depth, type, channels;
    bool interlaced, damaged, done;
    bool has_clear;
    uint16_t clear[3]; /* The colour that is transparent. */
    uint8_t *palette;  /* 256 times red, green, blue and alpha. */
    uint32_t pixel;    /* Bytes from one to the one before, at least 1. */
    uint8_t *line;     /* The last row, and the start of the next one over it. */

    uint32_t taken;    /* From the ring. */
    uint32_t row, in_row, row_size;
    uint8_t filter, pass;
    uint32_t pass_w, pass_h;
    uint8_t corner[8]; /* What was above the last pixel. */
    uint32_t x0, x1, y0, y1;
} png_t;

static const uint8_t passes[7][4] = {/* x0, dx, y0, dy */
                                     {0, 8, 0, 8}, {4, 8, 0, 8}, {0, 4, 4, 8}, {2, 4, 0, 4},
                                     {0, 2, 2, 4}, {1, 2, 0, 2}, {0, 1, 1, 2}};

static uint32_t bytes_for(const png_t *g, uint32_t width)
{
    return (uint32_t)(((uint64_t)width * g->channels * g->depth + 7) / 8);
}

/* The data of all IDAT chunks, one after the other. Too many empty ones are its end. */
static int next(picture_t *p)
{
    png_t *g = p->state;
    for (int empty = 0; !g->chunk; empty++) {
        if (empty > EMPTY)
            return -1;
        uint8_t head[12];
        for (int i = 0; i < 12; i++) { /* The checksum of the last one, a length and a name. */
            int c = next_byte(p, &g->in);
            if (c < 0)
                return -1;
            head[i] = (uint8_t)c;
        }
        if (memcmp(head + 8, "IDAT", 4))
            return -1;
        g->chunk = big32(head + 4);
    }
    g->chunk--;
    return next_byte(p, &g->in);
}

static bool header_fits(png_t *g, const uint8_t *b)
{
    static const uint8_t channels[7] = {1, 0, 3, 1, 2, 0, 4}, depths[7] = {31, 0, 24, 15, 24, 0, 24};
    g->depth = b[8];
    g->type = b[9];
    g->interlaced = b[12];
    if (g->type > 6 || !channels[g->type] || (g->depth & (g->depth - 1)) || !(depths[g->type] & g->depth) ||
        b[10] || b[11] || b[12] > 1)
        return false;
    g->channels = channels[g->type];
    g->pixel = (uint32_t)(g->channels * g->depth + 7) / 8;
    return true;
}

static picture_result_t open(picture_t *p, png_t *g)
{
    uint8_t b[33];
    uint32_t at = 33;
    if (!picture_read_at(p, 0, b, 33) || big32(b + 8) != 13 || memcmp(b + 12, "IHDR", 4))
        return PICTURE_DAMAGED;
    p->width = big32(b + 16);
    p->height = big32(b + 20);
    if (!p->width || !p->height || !header_fits(g, b + 16))
        return PICTURE_DAMAGED;
    if (p->width > 0xFFFF || p->height > 0xFFFF)
        return PICTURE_LARGE;
    if (g->type == 3) {
        g->palette = picture_take(p, 256 * 4);
        if (!g->palette)
            return PICTURE_LARGE;
        for (int i = 0; i < 1024; i++)
            g->palette[i] = i % 4 == 3 ? 255 : 0;
    }
    for (int chunks = 0;; chunks++) {
        if (chunks > 500 || !picture_read_at(p, at, b, 8))
            return PICTURE_DAMAGED;
        uint32_t size = big32(b);
        if (!memcmp(b + 4, "IDAT", 4))
            break;
        if (size > p->source.size || !memcmp(b + 4, "IEND", 4))
            return PICTURE_DAMAGED;
        at += 8;
        if (!memcmp(b + 4, "PLTE", 4) && g->palette) {
            if (size % 3 || size > 768)
                return PICTURE_DAMAGED;
            for (uint32_t k = 0, n; k < size; k += n) {
                n = size - k < 30 ? size - k : 30;
                if (!picture_read_at(p, at + k, b, n))
                    return PICTURE_DAMAGED;
                for (uint32_t i = 0; i < n; i++)
                    g->palette[(k + i) / 3 * 4 + i % 3] = b[i];
            }
        } else if (!memcmp(b + 4, "tRNS", 4) && g->palette) {
            for (uint32_t k = 0, n; k < size && k < 256; k += n) {
                n = size - k < 32 ? size - k : 32;
                if (!picture_read_at(p, at + k, b, n))
                    return PICTURE_DAMAGED;
                for (uint32_t i = 0; i < n; i++)
                    g->palette[(k + i) * 4 + 3] = b[i];
            }
        } else if (!memcmp(b + 4, "tRNS", 4) && g->channels != 2 && g->channels != 4) {
            if (size != 2u * g->channels || !picture_read_at(p, at, b, size))
                return PICTURE_DAMAGED;
            for (int k = 0; k < g->channels; k++)
                g->clear[k] = (uint16_t)big16(b + 2 * k);
            g->has_clear = true;
        }
        if (p->source.size - at < size + 4)
            return PICTURE_DAMAGED;
        at += size + 4;
    }
    g->data = at;

    /* Smaller pictures need no more history than they have bytes. */
    uint32_t ring = 1024;
    uint64_t all = ((uint64_t)bytes_for(g, p->width) + 1) * p->height;
    if (g->interlaced)
        all = 3 * all + 1024;
    while (ring < 32768 && ring < all)
        ring *= 2;
    g->z.ring = picture_take(p, ring);
    g->z.mask = ring - 1;
    g->z.next = next;
    g->line = picture_take(p, bytes_for(g, p->width));
    bool room = g->z.ring && g->line && picture_pieces_room(p, &g->in, BUFFER, p->source.size);
    return room ? PICTURE_MORE : PICTURE_LARGE;
}

picture_result_t picture_png_open(picture_t *p)
{
    png_t *g = p->state = picture_take(p, sizeof *g);
    if (!g)
        return PICTURE_LARGE;
    memset(g, 0, sizeof *g);
    return open(p, g);
}

/* Sets the size of the next pass that has pixels. */
static bool begin_pass(picture_t *p, png_t *g)
{
    for (; g->pass < 7; g->pass++) {
        const uint8_t *s = passes[g->pass];
        g->pass_w = (p->width + s[1] - 1 - s[0]) / s[1];
        g->pass_h = (p->height + s[3] - 1 - s[2]) / s[3];
        if (p->width > s[0] && p->height > s[2])
            break;
    }
    g->row = g->in_row = 0;
    g->row_size = bytes_for(g, g->pass_w);
    memset(g->line, 0, g->row_size);
    return g->pass < 7;
}

void picture_png_view(picture_t *p)
{
    png_t *g = p->state;
    picture_sink_needs(&p->sink, &g->x0, &g->x1, &g->y0, &g->y1);
    picture_inflate_start(&g->z);
    pieces_seek(&g->in, g->data + 8);
    uint8_t size[4];
    g->chunk = picture_read_at(p, g->data, size, 4) ? big32(size) : 0;
    g->damaged = g->done = false;
    g->filter = 0;
    g->taken = g->row = g->in_row = 0;
    g->row_size = bytes_for(g, p->width);
    g->pass_h = p->height;
    g->pass = 0;
    memset(g->line, 0, g->row_size);
    if (g->interlaced)
        begin_pass(p, g);
    /* The two bytes of zlib. */
    int method = next(p), flags = next(p);
    if (method < 0 || flags < 0 || (method & 15) != 8 || (flags & 32) || (method << 8 | flags) % 31)
        g->damaged = true;
}

/* Colours of `n` pixels from the finished row, over what lies under a transparent one. */
static void colours(const png_t *g, uint32_t x, uint32_t n, uint8_t *out)
{
    const uint8_t *line = g->line;
    unsigned wide = g->depth == 16 ? 2 : 1, most = (1u << (g->depth < 8 ? g->depth : 8)) - 1;
    for (uint32_t i = 0; i < n; i++, x++, out += 3) {
        const uint8_t *from = line + (size_t)x * g->pixel;
        unsigned alpha = 255, value[3];
        if (g->depth < 8) {
            unsigned at = x * g->depth;
            value[0] = line[at >> 3] >> (8 - g->depth - (at & 7)) & most;
        } else {
            value[0] = from[0];
        }
        if (g->has_clear) {
            alpha = 0;
            for (unsigned c = 0; c < g->channels; c++)
                if ((g->depth == 16 ? big16(from + 2 * c) : c ? from[c] : value[0]) != g->clear[c])
                    alpha = 255;
        }
        if (g->type == 3) {
            const uint8_t *entry = g->palette + 4 * value[0];
            value[0] = entry[0];
            value[1] = entry[1];
            value[2] = entry[2];
            alpha = entry[3];
        } else if (g->channels >= 3) {
            value[1] = from[wide];
            value[2] = from[2 * wide];
            if (g->channels == 4)
                alpha = from[3 * wide];
        } else {
            if (g->depth < 8)
                value[0] = value[0] * 255 / most;
            value[1] = value[2] = value[0];
            if (g->channels == 2)
                alpha = from[wide];
        }
        for (int c = 0; c < 3; c++)
            out[c] = (uint8_t)(alpha == 255 ? value[c]
                                            : (value[c] * alpha + UNDER * (255 - alpha) + 127) / 255);
    }
}

static void show_row(picture_t *p, png_t *g)
{
    uint8_t rgb[SPAN * 3];
    if (g->row < g->y0 || g->row >= g->y1)
        return;
    for (int c = 0; c < 3; c++)
        picture_sink_begin(&p->sink, c, g->x0, 1);
    for (uint32_t x = g->x0; x < g->x1; x += SPAN) {
        uint32_t n = g->x1 - x < SPAN ? g->x1 - x : SPAN;
        colours(g, x, n, rgb);
        for (int c = 0; c < 3; c++)
            picture_sink_feed(&p->sink, c, rgb + c, 3, (int)n);
    }
    for (int c = 0; c < 3; c++)
        picture_sink_end(&p->sink, c);
    picture_sink_down(&p->sink, g->row, g->row + 1);
    p->work -= (int32_t)((g->x1 - g->x0) / 3 + 12);
}

static void show_pass(picture_t *p, png_t *g)
{
    const uint8_t *s = passes[g->pass];
    uint32_t y = g->row * s[3] + s[2];
    if (y < g->y0 || y >= g->y1)
        return;
    for (int32_t r = picture_sink_first(&p->sink, y); r < p->sink.rows; r++) {
        uint32_t middle = picture_sink_row(&p->sink, r);
        if (middle > y)
            break;
        if (middle < y)
            continue;
        for (int c = 0; c < p->sink.columns; c++) {
            uint32_t x = picture_sink_column(&p->sink, c);
            uint8_t rgb[3];
            if (x < s[0] || (x - s[0]) % s[1])
                continue;
            colours(g, (x - s[0]) / s[1], 1, rgb);
            picture_sink_put(&p->sink, c, r, rgb);
        }
        p->work -= 60;
    }
}

static uint8_t paeth(int a, int b, int c)
{
    int pa = b - c, pb = a - c, pc = pa + pb;
    pa = pa < 0 ? -pa : pa;
    pb = pb < 0 ? -pb : pb;
    pc = pc < 0 ? -pc : pc;
    return (uint8_t)(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

/* Turns `n` bytes of a row back, over the row above. */
static void unfilter(png_t *g, const uint8_t *in, uint32_t n)
{
    uint8_t *line = g->line + g->in_row;
    uint32_t back = g->pixel, i = 0;
    switch (g->filter) {
    case 0:
        memcpy(line, in, n);
        break;
    case 1:
        for (; i < n; i++)
            line[i] = (uint8_t)(in[i] + (g->in_row + i >= back ? line[(int32_t)i - (int32_t)back] : 0));
        break;
    case 2:
        for (; i < n; i++)
            line[i] = (uint8_t)(line[i] + in[i]);
        break;
    case 3:
        for (; i < n; i++) {
            unsigned left = g->in_row + i >= back ? line[(int32_t)i - (int32_t)back] : 0;
            line[i] = (uint8_t)(in[i] + (left + line[i]) / 2);
        }
        break;
    default:
        for (; i < n; i++) {
            uint32_t k = (g->in_row + i) % back;
            bool first = g->in_row + i < back;
            uint8_t up = line[i];
            line[i] = (uint8_t)(in[i] + (first ? up : paeth(line[(int32_t)i - (int32_t)back], up,
                                                           g->corner[k])));
            g->corner[k] = up;
        }
    }
    g->in_row += n;
}

/* Empties the ring into rows. True when the last one is there. */
static bool rows(picture_t *p, png_t *g)
{
    while (g->taken != g->z.written) {
        uint32_t at = g->taken & g->z.mask;
        uint32_t n = g->z.written - g->taken, whole = g->z.mask + 1 - at;
        if (!g->in_row && !g->filter) {
            uint8_t filter = g->z.ring[at];
            g->taken++;
            if (filter > 4)
                return g->damaged = true;
            g->filter = (uint8_t)(filter | 8); /* Not 0, to tell that it is read. */
            continue;
        }
        n = n < whole ? n : whole;
        n = n < g->row_size - g->in_row ? n : g->row_size - g->in_row;
        uint8_t filter = g->filter;
        g->filter &= 7;
        unfilter(g, g->z.ring + at, n);
        g->filter = filter;
        g->taken += n;
        if (g->in_row < g->row_size)
            continue;
        g->filter = 0;
        g->in_row = 0;
        if (g->interlaced)
            show_pass(p, g);
        else
            show_row(p, g);
        g->row++;
        p->work -= 2;
        if (!g->interlaced && g->row >= g->y1)
            return true;
        if (g->row == g->pass_h) {
            g->pass++;
            if (!begin_pass(p, g))
                return true;
        }
    }
    return false;
}

picture_result_t picture_png_step(picture_t *p)
{
    png_t *g = p->state;
    uint32_t burst = (g->z.mask + 1) / 2 < BURST ? (g->z.mask + 1) / 2 : BURST;
    while (p->work > 0 && !g->damaged && !g->done) {
        uint32_t before = g->z.written;
        inflate_result_t r = picture_inflate(p, &g->z, burst);
        p->work -= (int32_t)((g->z.written - before) / 6 + 1);
        g->done = rows(p, g);
        if (r != INFLATE_MORE && !g->done)
            g->damaged = true; /* Rows are missing. */
    }
    return g->damaged ? PICTURE_DAMAGED : g->done ? PICTURE_DONE : PICTURE_MORE;
}
