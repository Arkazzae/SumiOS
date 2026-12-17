#include "gfx/text.h"

#include <string.h>

#include "gfx/font.h"

/* Positions along the line are in 1/16 px. Widths stop growing at LIMIT, so no sum can overflow. */
enum { LIMIT = 1 << 28 };

typedef struct {
    const uint8_t *p;
    unsigned shift; /* 0 for the low half of *p, 4 for the high half. */
    int run;
    int fill; /* What the run writes, or -1 to keep the row above. */
} reader_t;

static inline int min(int a, int b)
{
    return a < b ? a : b;
}

/* Whole pixels, halves rounded up, as the design kit places glyphs. */
static inline int px(int32_t v)
{
    return (v + 8) >> 4;
}

uint32_t gfx_utf8(const char **s, const char *end)
{
    static const uint32_t least[] = {0, 0x80, 0x800, 0x10000};
    if (*s >= end)
        return 0;
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t c = p[0];
    int n = c < 0x80 ? 0 : c < 0xc0 ? -1 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : c < 0xf8 ? 3 : -1;
    *s += 1;
    if (n <= 0)
        return n ? 0xfffd : c;
    if (end - *s < n)
        return 0xfffd;
    c &= 0x3fu >> n;
    for (int i = 1; i <= n; i++) {
        if ((p[i] & 0xc0) != 0x80)
            return 0xfffd;
        c = c << 6 | (p[i] & 0x3fu);
    }
    if (c < least[n] || c > 0x10ffff || (c >= 0xd800 && c < 0xe000))
        return 0xfffd;
    *s += n;
    return c;
}

static const gfx_glyph_t *glyph(const gfx_font_t *f, uint32_t c)
{
    for (const gfx_range_t *r = f->ranges, *e = r + f->range_count; r < e && c >= r->first; r++) {
        if (c - r->first < r->count)
            return &f->glyphs[r->glyph + c - r->first];
    }
    return &f->glyphs[f->missing];
}

static int32_t advance(const gfx_font_t *f, const char *text, const char *end, int track)
{
    int32_t w = 0;
    while (text < end && w < LIMIT && w > -LIMIT)
        w += glyph(f, gfx_utf8(&text, end))->advance * 16 + track;
    return w;
}

/* Runs are a few pixels long, so they are written one by one: a call to memset would cost more. */
static void decode_row(reader_t *r, uint8_t *row, int w)
{
    const uint8_t *p = r->p;
    unsigned shift = r->shift;
    int run = r->run, fill = r->fill;
    for (uint8_t *end = row + w; row < end; row++) {
        if (run) {
            run--;
            if (fill >= 0)
                *row = (uint8_t)fill;
            continue;
        }
        unsigned v = *p >> shift & 15;
        p += shift >> 2;
        shift ^= 4;
        if (v - 1 < 14) {
            *row = (uint8_t)(v | v << 4);
            continue;
        }
        unsigned n = *p >> shift & 15;
        p += shift >> 2;
        shift ^= 4;
        run = v ? (int)n + 1 : n < 8 ? (int)n : (int)n - 8;
        fill = v ? -1 : n < 8 ? 0 : 255;
        if (v)
            continue;
        *row = (uint8_t)fill;
    }
    *r = (reader_t){p, shift, run, fill};
}

static void bitmap(gfx_surface_t *s, const uint8_t *b, int x, int y, gfx_ink_t ink)
{
    const gfx_rect_t *c = &s->clip;
    int w = b[0], h = b[1];
    x += (int8_t)b[2];
    y += (int8_t)b[3];
    if (x >= c->x + c->w || x + w <= c->x || y >= c->y + c->h || y + h <= c->y)
        return;

    uint8_t row[GFX_GLYPH_W_MAX];
    memset(row, 0, (size_t)w);
    reader_t r = {b + 4, 0, 0, 0};
    for (int end = min(y + h, c->y + c->h); y < end; y++) {
        decode_row(&r, row, w);
        if (y >= c->y)
            gfx_blend_row(s, x, y, w, row, ink);
    }
}

/* Draws from `pen` until the glyphs are past the clip, and returns where the pen stopped. */
static int32_t draw(gfx_surface_t *s, int32_t pen, int y, const char *text, const char *end,
                    const gfx_style_t *style)
{
    const gfx_font_t *f = style->font;
    int right = s->clip.x + s->clip.w + GFX_GLYPH_W_MAX;
    while (text < end && (style->track < 0 || px(pen) < right)) {
        const gfx_glyph_t *g = glyph(f, gfx_utf8(&text, end));
        bitmap(s, f->data + g->bitmap, px(pen), y, style->ink);
        if (g->mark)
            bitmap(s, f->data + f->marks[g->mark - 1], px(pen), y, style->ink);
        pen += g->advance * 16 + style->track;
    }
    return pen;
}

/* The text followed by `tail`, placed as the design kit places it. Plain text is centred on
 * whole pixels, rounded to the left. Tracked text is centred to a sixteenth, then every glyph is
 * rounded. */
static int line(gfx_surface_t *s, int x, int y, const char *text, size_t len, const char *tail,
                const gfx_style_t *style)
{
    const char *tail_end = tail + strlen(tail);
    int track = style->track;
    int32_t width = advance(style->font, text, text + len, track) +
                    advance(style->font, tail, tail_end, track);
    int32_t ink = width - track;
    int32_t pen = x * 16;
    if (style->align == GFX_RIGHT)
        pen -= ink;
    else if (style->align == GFX_CENTER)
        pen -= track ? ink / 2 : (ink + 16) / 32 * 16;
    pen = draw(s, pen, y, text, text + len, style);
    draw(s, pen, y, tail, tail_end, style);
    return px(width);
}

int gfx_text_width(const gfx_font_t *font, const char *text, size_t len, int track)
{
    return px(advance(font, text, text + len, track));
}

size_t gfx_text_fit(const gfx_font_t *font, const char *text, size_t len, int track, int width)
{
    const char *p = text, *end = text + len;
    int32_t room = width < -LIMIT / 16 ? -LIMIT : width > LIMIT / 16 ? LIMIT : width * 16;
    int32_t w = 0;
    while (p < end) {
        const char *next = p;
        w += glyph(font, gfx_utf8(&next, end))->advance * 16 + track;
        if (w > room + 7)
            break;
        if (w < -LIMIT)
            w = -LIMIT;
        p = next;
    }
    return (size_t)(p - text);
}

int gfx_text(gfx_surface_t *s, int x, int y, const char *text, size_t len, const gfx_style_t *style)
{
    return line(s, x, y, text, len, "", style);
}

int gfx_text_ellipsis(gfx_surface_t *s, int x, int y, const char *text, size_t len, int width,
                      const gfx_style_t *style)
{
    static const char dots[] = "\xe2\x80\xa6"; /* U+2026 */
    const gfx_font_t *f = style->font;
    if (gfx_text_width(f, text, len, style->track) <= width)
        return line(s, x, y, text, len, "", style);
    int room = width - gfx_text_width(f, dots, 3, style->track);
    size_t n = gfx_text_fit(f, text, len, style->track, room);
    while (n && text[n - 1] == ' ')
        n--;
    return line(s, x, y, text, n, dots, style);
}
