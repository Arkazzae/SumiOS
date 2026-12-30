/* BMP without compression, 1 to 32 bits. Rows are read where they lie, so a view reads only what it
 * needs, and not every row of a picture that is much larger than the screen. A row may take several
 * steps.
 *
 * Most files have the last row first. They are read in the order of the file all the same, as a picture
 * that stands on its head, because the card is slow to go back. */
#include "internal.h"

enum { BUFFER = 2048, SPAN = 64 };

typedef struct {
    pieces_t in;
    uint32_t data, stride, depth;
    bool damaged;
    uint8_t palette[256][3];
    struct {
        uint32_t mask;
        uint8_t shift, bits;
    } part[3];
    uint32_t x0, x1, y1, y, step;
    uint32_t x, held; /* In the row that is being read, and the byte with the pixel before. */
    bool begun;
} bmp_t;

static bool masks(bmp_t *g, const uint32_t mask[3])
{
    for (int c = 0; c < 3; c++) {
        uint32_t m = mask[c];
        int shift = 0, bits = 0;
        if (!m)
            return false;
        while (!(m & 1)) {
            m >>= 1;
            shift++;
        }
        while (m & 1) {
            m >>= 1;
            bits++;
        }
        if (m)
            return false;
        if (bits > 8) { /* The high ones are enough. */
            shift += bits - 8;
            bits = 8;
        }
        g->part[c].mask = (1u << bits) - 1;
        g->part[c].shift = (uint8_t)shift;
        g->part[c].bits = (uint8_t)bits;
    }
    return true;
}

static picture_result_t open(picture_t *p, bmp_t *g)
{
    uint8_t b[66];
    uint32_t mask[3] = {0xFF0000, 0xFF00, 0xFF}, kind = 0, colours = 0, entry = 4;
    if (!picture_read_at(p, 0, b, 18))
        return PICTURE_DAMAGED;
    g->data = little32(b + 10);
    uint32_t head = little32(b + 14);
    if (head == 12) {
        if (!picture_read_at(p, 18, b + 18, 8))
            return PICTURE_DAMAGED;
        p->width = little16(b + 18);
        p->height = little16(b + 20);
        g->depth = little16(b + 24);
        p->turn = 4;
        entry = 3;
    } else {
        if (head < 40 || head > 256 || !picture_read_at(p, 18, b + 18, 36))
            return PICTURE_DAMAGED;
        uint32_t h = little32(b + 22);
        p->turn = h >> 31 ? 1 : 4;
        p->width = little32(b + 18);
        p->height = h >> 31 ? 0u - h : h;
        g->depth = little16(b + 28);
        kind = little32(b + 30);
        colours = little32(b + 46);
    }
    if (!p->width || !p->height || p->width >> 31)
        return PICTURE_DAMAGED;
    if (p->width > 0xFFFF || p->height > 0xFFFF)
        return PICTURE_LARGE;
    if (kind && (kind != 3 || g->depth < 16))
        return PICTURE_FOREIGN; /* Run lengths, or a JPEG inside. */
    if (g->depth == 16 && !kind) {
        mask[0] = 0x7C00;
        mask[1] = 0x3E0;
        mask[2] = 0x1F;
    }
    if (kind) {
        if (!picture_read_at(p, 54, b + 54, 12))
            return PICTURE_DAMAGED;
        for (int c = 0; c < 3; c++)
            mask[c] = little32(b + 54 + 4 * c);
    }
    if (g->depth <= 8) {
        if (!g->depth || g->depth == 2 || (g->depth & (g->depth - 1)))
            return PICTURE_DAMAGED;
        if (!colours || colours > 1u << g->depth)
            colours = 1u << g->depth;
        for (uint32_t i = 0; i < colours; i++) {
            const uint8_t *from = b + i % 16 * entry;
            uint32_t n = colours - i < 16 ? colours - i : 16;
            if (from == b && !picture_read_at(p, 14 + head + i * entry, b, (n - 1) * entry + 3))
                return PICTURE_DAMAGED;
            g->palette[i][0] = from[2];
            g->palette[i][1] = from[1];
            g->palette[i][2] = from[0];
        }
    } else if ((g->depth != 16 && g->depth != 24 && g->depth != 32) || !masks(g, mask)) {
        return PICTURE_DAMAGED;
    }
    g->stride = (p->width * g->depth + 31) / 32 * 4;
    if (g->data > p->source.size || g->data < 14 + head)
        return PICTURE_DAMAGED;
    return picture_pieces_room(p, &g->in, BUFFER, p->source.size) ? PICTURE_MORE : PICTURE_LARGE;
}

picture_result_t picture_bmp_open(picture_t *p)
{
    bmp_t *g = p->state = picture_take(p, sizeof *g);
    if (!g)
        return PICTURE_LARGE;
    memset(g, 0, sizeof *g);
    return open(p, g);
}

void picture_bmp_view(picture_t *p)
{
    bmp_t *g = p->state;
    picture_sink_needs(&p->sink, &g->x0, &g->x1, &g->y, &g->y1);
    g->x0 &= ~7u;
    g->step = p->height / p->sink.to_h / 2;
    g->step += !g->step;
    g->damaged = g->begun = false;
}

/* Goes on with the row. False when the file does not have it. */
static bool row(picture_t *p, bmp_t *g)
{
    uint8_t rgb[SPAN * 3];
    uint32_t size = g->depth / 8;
    if (!g->begun) {
        uint64_t at = (uint64_t)g->y * g->stride + g->x0 * g->depth / 8 + g->data;
        if (at >= p->source.size)
            return false;
        pieces_go(&g->in, (uint32_t)at);
        if (g->in.next == g->in.count && !picture_near(p, (uint32_t)at))
            return true;
        for (int c = 0; c < 3; c++)
            picture_sink_begin(&p->sink, c, g->x0, 1);
        g->x = g->x0;
        g->begun = true;
    }
    uint32_t x = g->x, held = g->held;
    while (x < g->x1 && p->work > 0) {
        uint32_t n = 0;
        for (; n < SPAN && x < g->x1; n++, x++) {
            uint8_t *out = rgb + 3 * n;
            if (g->depth <= 8) {
                uint32_t bit = x * g->depth & 7;
                if (!bit) {
                    int c = next_byte(p, &g->in);
                    if (c < 0)
                        return false;
                    held = (uint32_t)c;
                }
                memcpy(out, g->palette[held >> (8 - g->depth - bit) & ((1u << g->depth) - 1)], 3);
                continue;
            }
            uint32_t v = 0;
            for (uint32_t i = 0; i < size; i++) {
                int c = next_byte(p, &g->in);
                if (c < 0)
                    return false;
                v |= (uint32_t)c << 8 * i;
            }
            for (int c = 0; c < 3; c++) {
                uint32_t part = v >> g->part[c].shift & g->part[c].mask;
                out[c] = (uint8_t)(g->part[c].bits == 8 ? part : part * 255 / g->part[c].mask);
            }
        }
        for (int c = 0; c < 3; c++)
            picture_sink_feed(&p->sink, c, rgb + c, 3, (int)n);
        p->work -= (int32_t)(n / 2);
    }
    g->x = x;
    g->held = held;
    if (x < g->x1)
        return true;
    for (int c = 0; c < 3; c++)
        picture_sink_end(&p->sink, c);
    picture_sink_down(&p->sink, g->y, g->y + g->step);
    g->begun = false;
    g->y += g->step;
    return true;
}

picture_result_t picture_bmp_step(picture_t *p)
{
    bmp_t *g = p->state;
    while (p->work > 0 && !g->damaged && g->y < g->y1)
        g->damaged = !row(p, g);
    return g->damaged ? PICTURE_DAMAGED : g->y >= g->y1 ? PICTURE_DONE : PICTURE_MORE;
}
