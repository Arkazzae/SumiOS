#include "gfx/text.h"

#include <string.h>

#include "gfx/color.h"
#include "gfx/font.h"
#include "word.h"

/* Positions along the line are in 1/16 px. Widths stop growing at LIMIT, so no sum can overflow. */
enum { LIMIT = 1 << 28 };

static inline int min(int a, int b)
{
    return a < b ? a : b;
}

static inline int max(int a, int b)
{
    return a > b ? a : b;
}

/* Four bytes from any address. The S3 loads unaligned words in hardware. */
static inline uint32_t load(const uint8_t *p)
{
#ifdef __XTENSA__
    return *(const gfx_word_t *)(const void *)p;
#else
    uint32_t v;
    memcpy(&v, p, sizeof v);
    return v;
#endif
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

/* Eight pixels of the same level `d` under coverage `cover`, all at once. Each byte holds two
 * lanes of 4 bits; the arithmetic is gfx_blend_row's for every level, with wrapping. */
static inline uint32_t blend8(uint32_t cover, unsigned d, unsigned ink)
{
    uint32_t base = d * 0x0f0f0f0fu + 0x07070707u, k = ink - d;
    uint32_t even = base + (cover & 0x0f0f0f0fu) * k;
    uint32_t odd = base + (cover >> 4 & 0x0f0f0f0fu) * k;
    even = (even + 0x01010101u + (even >> 4 & 0x0f0f0f0fu)) >> 4 & 0x0f0f0f0fu;
    odd = (odd + 0x01010101u + (odd >> 4 & 0x0f0f0f0fu)) >> 4 & 0x0f0f0f0fu;
    return even | odd << 4;
}

/* Eight pixels over a word that already has something in it. Out of line, so that the loop that
 * calls it keeps its values in registers. */
__attribute__((noinline)) static void put8(gfx_word_t *p, uint32_t old, uint32_t cover,
                                           unsigned ink)
{
    uint32_t mask = ((cover | cover >> 1 | cover >> 2 | cover >> 3) & 0x11111111u) * 15;
    uint32_t under = old & mask;
    unsigned d = under >> __builtin_ctz(mask) & 15;
    if (under == (d * 0x11111111u & mask)) {
        *p = old ^ ((old ^ blend8(cover, d, ink)) & mask);
        return;
    }
    for (unsigned shift = 0; shift < 32; shift += 4) {
        unsigned a = (cover >> shift & 15) * 17, level = old >> shift & 15;
        level = gfx_div255(level * (255 - a) + ink * a + 127);
        old = (old & ~(15u << shift)) | level << shift;
    }
    *p = old;
}

static inline void put(gfx_word_t *p, uint32_t cover, unsigned ink, bool white)
{
    if (!cover)
        return;
    uint32_t old = *p;
    if (old)
        put8(p, old, cover, ink);
    else
        *p = white ? cover : blend8(cover, 0, ink);
}

/* Words of eight pixels on the surface. Glyph rows are read four bytes at a time from wherever
 * the word starts in the glyph, half a byte later when x is odd. Whatever lies outside the glyph
 * is cut by the masks of the first and last word. `white` is a constant, so that white over black
 * needs no arithmetic at all. */
__attribute__((always_inline)) static inline void words(gfx_surface_t *s, const uint8_t *bits,
                                                        int pitch, int x, int x0, int x1, int y0,
                                                        int y1, unsigned ink, bool white)
{
    int odd = x & 1, first = x0 & ~7, n = ((x1 - 1) >> 3) - (x0 >> 3);
    uint32_t carry = -(uint32_t)odd, head = ~0u << (x0 & 7) * 4;
    uint32_t tail = ~0u >> (7 - ((x1 - 1) & 7)) * 4;
    if (!n)
        head &= tail;
    const uint8_t *g = bits + ((first - x - odd) >> 1);
    uint8_t *row = (uint8_t *)s->pixels + (size_t)y0 * s->stride + (first >> 1);
    for (; y0 < y1; y0++, g += pitch, row += s->stride) {
        const uint8_t *q = g;
        gfx_word_t *p = (gfx_word_t *)(void *)row;
        uint32_t keep = head;
        for (int k = 0;; k++, p++, q += 4) {
            uint32_t cover = (load(q) >> odd * 4 | ((uint32_t)q[4] << 28 & carry)) & keep;
            put(p, cover, ink, white);
            if (k == n)
                break;
            keep = k + 1 == n ? tail : ~0u;
        }
    }
}

/* As gfx_mix565 with t = 17 c, with what depends only on c and the ink worked out once. */
static void rgb565(gfx_surface_t *s, const uint8_t *bits, int pitch, int x, int x0, int x1, int y0,
                   int y1, uint16_t ink)
{
    uint32_t wide = (ink | (uint32_t)ink << 16) & 0x07e0f81f, part[16];
    uint8_t keep[16];
    for (unsigned c = 0; c < 16; c++) {
        unsigned w = gfx_div255(c * 17 * 32 + 127);
        keep[c] = (uint8_t)(32 - w);
        part[c] = wide * w + 0x02008010;
    }
    int first = x0 - x, end = x1 - x;
    uint8_t *row = (uint8_t *)s->pixels + (size_t)y0 * s->stride + x0 * 2;
    for (; y0 < y1; y0++, bits += pitch, row += s->stride) {
        uint16_t *p = (uint16_t *)(void *)row;
        /* Up to eight pixels from one word of the glyph, until the rest of the word is empty. */
        for (int i = first; i < end;) {
            uint32_t word = load(bits + (i >> 1)) >> (i & 1) * 4;
            int stop = min(end, (i | 1) + 7);
            for (; word && i < stop; i++, word >>= 4) {
                unsigned c = word & 15;
                uint16_t *q = p + (i - first);
                if (c == 15) {
                    *q = ink;
                } else if (c) {
                    uint32_t m = ((*q | (uint32_t)*q << 16) & 0x07e0f81f) * keep[c] + part[c];
                    m = m >> 5 & 0x07e0f81f;
                    *q = (uint16_t)(m | m >> 16);
                }
            }
            i = stop;
        }
    }
}

static void bitmap(gfx_surface_t *s, const uint8_t *b, int x, int y, gfx_ink_t ink)
{
    const gfx_rect_t *c = &s->clip;
    int w = b[0], h = b[1], pitch = (w + 1) / 2;
    x += (int8_t)b[2];
    y += (int8_t)b[3];
    int x0 = max(x, c->x), x1 = min(x + w, c->x + c->w);
    int y0 = max(y, c->y), y1 = min(y + h, c->y + c->h);
    if (x0 >= x1 || y0 >= y1 || !ink.alpha)
        return;
    const uint8_t *bits = b + 4 + (y0 - y) * pitch;
    s->dirty_x0 = (int16_t)min(s->dirty_x0, x0);
    s->dirty_x1 = (int16_t)max(s->dirty_x1, x1);

    bool whole = s->stride % 4 == 0 && (uintptr_t)s->pixels % 4 == 0;
    unsigned level = ink.value & 15u;
    if (ink.alpha == 255 && s->format == GFX_WHITE4 && whole && level == 15) {
        words(s, bits, pitch, x, x0, x1, y0, y1, 15, true);
    } else if (ink.alpha == 255 && s->format == GFX_WHITE4 && whole) {
        words(s, bits, pitch, x, x0, x1, y0, y1, level, false);
    } else if (ink.alpha == 255 && s->format == GFX_RGB565) {
        rgb565(s, bits, pitch, x, x0, x1, y0, y1, ink.value);
    } else {
        uint8_t cover[GFX_GLYPH_W_MAX];
        for (; y0 < y1; y0++, bits += pitch) {
            for (int i = 0; i < w; i++)
                cover[i] = (uint8_t)((bits[i >> 1] >> (i & 1) * 4 & 15) * 17);
            gfx_blend_row(s, x, y0, w, cover, ink);
        }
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
