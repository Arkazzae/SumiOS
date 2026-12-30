/* The first image of a GIF, 87a or 89a. Interlaced ones show the nearest row, without a mean of
 * those around it. */
#include "internal.h"

enum { BUFFER = 4096, SPAN = 64, CODES = 4096, NOTHING = 0xFFFF };

typedef struct {
    pieces_t in;
    uint32_t data; /* The byte with the size of the first codes. */
    uint32_t palette_at, colours;
    uint8_t palette[256][3];
    int clear; /* The transparent colour, or -1. */
    bool interlaced, damaged, done;
    uint16_t before[CODES]; /* The code without its last colour. */
    uint8_t last[CODES];
    uint8_t string[CODES];

    uint32_t bits;
    int left;
    unsigned chunk; /* Bytes of the current block still to come. */
    unsigned size, first_size, next_code, old;
    uint8_t old_first;
    uint32_t x, line, x0, x1, y0, y1;
    unsigned pass;
    uint32_t y;
} gif_t;

/* While the headers are read. They may be thousands of small blocks. */
static int byte_at(picture_t *p, gif_t *g, uint32_t at)
{
    pieces_go(&g->in, at);
    return next_byte(p, &g->in);
}

static picture_result_t open(picture_t *p, gif_t *g)
{
    uint8_t b[13];
    uint32_t at = 13;
    if (!picture_pieces_room(p, &g->in, BUFFER, p->source.size))
        return PICTURE_LARGE;
    if (!picture_read_at(p, 0, b, 13))
        return PICTURE_DAMAGED;
    if (b[10] & 0x80) {
        g->palette_at = at;
        g->colours = 2u << (b[10] & 7);
        at += 3 * g->colours;
    }
    for (int i = 0;; i++) {
        int kind = byte_at(p, g, at);
        if (kind == 0x2C)
            break;
        if (i > 20000 || kind != 0x21)
            return PICTURE_DAMAGED;
        kind = byte_at(p, g, at + 1);
        at += 2;
        if (kind == 0xF9 && byte_at(p, g, at) >= 4) {
            int flags = byte_at(p, g, at + 1), clear = byte_at(p, g, at + 4);
            if (clear < 0)
                return PICTURE_DAMAGED;
            g->clear = flags & 1 ? clear : -1;
        }
        for (int size; (size = byte_at(p, g, at)); i++) {
            if (i > 20000 || size < 0)
                return PICTURE_DAMAGED;
            at += 1 + (uint32_t)size;
        }
        at++;
    }
    if (!picture_read_at(p, at, b, 10))
        return PICTURE_DAMAGED;
    p->width = little16(b + 5);
    p->height = little16(b + 7);
    g->interlaced = b[9] & 0x40;
    at += 10;
    if (b[9] & 0x80) {
        g->palette_at = at;
        g->colours = 2u << (b[9] & 7);
        at += 3 * g->colours;
    }
    if (!p->width || !p->height || !g->colours ||
        !picture_read_at(p, g->palette_at, g->palette, 3 * g->colours))
        return PICTURE_DAMAGED;
    if (g->clear >= 0)
        memset(g->palette[g->clear], UNDER, 3);
    g->data = at;
    return PICTURE_MORE;
}

picture_result_t picture_gif_open(picture_t *p)
{
    gif_t *g = p->state = picture_take(p, sizeof *g);
    if (!g)
        return PICTURE_LARGE;
    memset(g, 0, sizeof *g);
    g->clear = -1;
    return open(p, g);
}

static void restart(gif_t *g)
{
    g->size = g->first_size + 1;
    g->next_code = (1u << g->first_size) + 2;
    g->old = NOTHING;
}

void picture_gif_view(picture_t *p)
{
    gif_t *g = p->state;
    picture_sink_needs(&p->sink, &g->x0, &g->x1, &g->y0, &g->y1);
    pieces_seek(&g->in, g->data);
    int size = next_byte(p, &g->in);
    g->damaged = size < 1 || size > 8;
    g->done = false;
    g->first_size = g->damaged ? 8 : (unsigned)size;
    restart(g);
    g->bits = g->chunk = 0;
    g->left = 0;
    g->x = g->line = g->y = g->pass = 0;
    for (unsigned i = 0; i < 1u << g->first_size; i++) {
        g->before[i] = NOTHING;
        g->last[i] = (uint8_t)i;
    }
    for (int c = 0; c < 3; c++)
        picture_sink_begin(&p->sink, c, g->x0, 1);
}

/* The next code, -1 at the end of the data. */
static int code(picture_t *p, gif_t *g)
{
    while (g->left < (int)g->size) {
        if (!g->chunk) {
            int n = next_byte(p, &g->in);
            if (n <= 0)
                return -1;
            g->chunk = (unsigned)n;
        }
        int c = next_byte(p, &g->in);
        if (c < 0)
            return -1;
        g->chunk--;
        g->bits |= (uint32_t)c << g->left;
        g->left += 8;
    }
    int c = (int)(g->bits & ((1u << g->size) - 1));
    g->bits >>= g->size;
    g->left -= (int)g->size;
    return c;
}

static void end_row(picture_t *p, gif_t *g)
{
    static const uint8_t first[4] = {0, 4, 2, 1}, step[4] = {8, 8, 4, 2};
    if (g->y >= g->y0 && g->y < g->y1) {
        for (int c = 0; c < 3; c++)
            picture_sink_end(&p->sink, c);
        if (g->interlaced)
            picture_sink_exact(&p->sink, g->y);
        else
            picture_sink_down(&p->sink, g->y, g->y + 1);
    }
    for (int c = 0; c < 3; c++)
        picture_sink_begin(&p->sink, c, g->x0, 1);
    p->work -= 12;
    g->x = 0;
    g->line++;
    if (!g->interlaced) {
        g->y++;
        g->done = g->y >= g->y1;
        return;
    }
    g->y += step[g->pass];
    while (g->y >= p->height && g->pass < 3)
        g->y = first[++g->pass];
    g->done = g->line == p->height;
}

static void feed(picture_t *p, gif_t *g, const uint8_t *from, uint32_t n)
{
    uint8_t rgb[SPAN * 3];
    while (n && !g->done) {
        uint32_t part = p->width - g->x < n ? p->width - g->x : n;
        if (g->y >= g->y0 && g->y < g->y1) {
            uint32_t a = g->x > g->x0 ? g->x : g->x0;
            uint32_t b = g->x + part < g->x1 ? g->x + part : g->x1;
            while (a < b) {
                uint32_t m = b - a < SPAN ? b - a : SPAN;
                for (uint32_t i = 0; i < m; i++)
                    memcpy(rgb + 3 * i, g->palette[from[a - g->x + i]], 3);
                for (int c = 0; c < 3; c++)
                    picture_sink_feed(&p->sink, c, rgb + c, 3, (int)m);
                a += m;
                p->work -= (int32_t)(m / 4);
            }
        }
        from += part;
        n -= part;
        g->x += part;
        if (g->x == p->width)
            end_row(p, g);
    }
}

picture_result_t picture_gif_step(picture_t *p)
{
    gif_t *g = p->state;
    while (p->work > 0 && !g->damaged && !g->done) {
        unsigned clear = 1u << g->first_size;
        int c = code(p, g);
        p->work--;
        if (c < 0 || (unsigned)c == clear + 1) {
            g->damaged = true; /* Rows are missing. */
            break;
        }
        if ((unsigned)c == clear) {
            restart(g);
            continue;
        }
        unsigned at = (unsigned)c, n = CODES;
        if (at > g->next_code || (at == g->next_code && g->old == NOTHING) ||
            (g->old == NOTHING && at > clear)) {
            g->damaged = true;
            break;
        }
        if (at == g->next_code) { /* The last string and its first colour. */
            g->string[--n] = g->old_first;
            at = g->old;
        }
        for (; at != NOTHING && n; at = g->before[at])
            g->string[--n] = g->last[at];
        p->work -= (int32_t)((CODES - n) / 16);
        if (g->old != NOTHING && g->next_code < CODES) {
            g->before[g->next_code] = (uint16_t)g->old;
            g->last[g->next_code++] = g->string[n];
            if (g->next_code == 1u << g->size && g->size < 12)
                g->size++;
        }
        g->old = (unsigned)c;
        g->old_first = g->string[n];
        feed(p, g, g->string + n, CODES - n);
    }
    return g->damaged ? PICTURE_DAMAGED : g->done ? PICTURE_DONE : PICTURE_MORE;
}
