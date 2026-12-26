/* Helpers for full-colour apps. All coordinates are in panel pixels.
 * Text positions are baselines. */
#pragma once
#include "sumios.h"
#include "text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define T(id) text_in(os_language(), TEXT_##id)
enum { WHITE = 0xffffff };
#define Caption  OS_FONT_12
#define CaptionB OS_FONT_12_BOLD
#define Small    OS_FONT_14
#define SmallB   OS_FONT_14_BOLD
#define Row      OS_FONT_15
#define RowB     OS_FONT_15_BOLD
#define Medium   OS_FONT_17_BOLD
#define Title    OS_FONT_19_BOLD
#define Mono     OS_FONT_MONO_13
static inline uint16_t rgb(unsigned c)
{
    return gfx_rgb(c >> 16, c >> 8, c);
}
static inline gfx_ink_t ink(unsigned c)
{
    return (gfx_ink_t){rgb(c), 255};
}
static inline void clear(gfx_surface_t *s, unsigned c)
{
    gfx_clear(s, rgb(c));
}
static inline int width(const char *t, os_font_t f)
{
    return gfx_text_width(os_font(f), t, strlen(t), 0);
}
static inline int label(gfx_surface_t *s, int x, int y, const char *t, os_font_t f, unsigned col,
                        gfx_align_t align, int limit)
{
    const gfx_style_t st = {os_font(f), align, 0, ink(col)};
    return gfx_text_ellipsis(s, x, y, t, strlen(t), limit, &st);
}
#define L(x, y, t, f, c)      label(s, x, y, t, f, c, GFX_LEFT, 228 - (x))
#define R(x, y, t, f, c)      label(s, x, y, t, f, c, GFX_RIGHT, (x) - 12)
#define C(x, y, t, f, c)      label(s, x, y, t, f, c, GFX_CENTER, 216)
#define fit(x, y, t, f, c, n) label(s, x, y, t, f, c, GFX_LEFT, n)
#define FX                    GFX_FX
static inline void fill(gfx_surface_t *s, int x, int y, int w, int h, unsigned c)
{
    gfx_rect(s, x, y, w, h, ink(c));
}
static inline void box(gfx_surface_t *s, double x, double y, double w, double h, double r,
                       unsigned c)
{
    gfx_round_t b = {FX(x), FX(y), FX(w), FX(h), FX(r)};
    gfx_round(s, &b, ink(c));
}
static inline void circle(gfx_surface_t *s, double x, double y, double r, unsigned c)
{
    gfx_circle(s, FX(x), FX(y), FX(r), ink(c));
}
static inline void ring(gfx_surface_t *s, double x, double y, double r, double w, unsigned c)
{
    gfx_arc(s, FX(x), FX(y), FX(r), FX(w), 0, 65536, ink(c));
}
static inline void line(gfx_surface_t *s, double x, double y, double u, double v, double w,
                        unsigned c)
{
    const gfx_point_t p[] = {{FX(x), FX(y)}, {FX(u), FX(v)}};
    gfx_polyline(s, p, 2, FX(w), ink(c));
}
static inline void tri(gfx_surface_t *s, double a, double b, double c, double d, double e, double f,
                       unsigned col)
{
    const gfx_point_t p[] = {{FX(a), FX(b)}, {FX(c), FX(d)}, {FX(e), FX(f)}};
    gfx_polygon(s, p, 3, ink(col));
}
static inline void message(gfx_surface_t *s, unsigned bg, unsigned fg, const char *title,
                           const char *sub)
{
    clear(s, bg);
    C(120, sub && *sub ? 61 : 74, title, Medium, fg);
    if (sub && *sub)
        C(120, 86, sub, Small, fg);
}
static inline int step(int i, int delta, int n)
{
    if (n <= 0)
        return 0;
    return (i + delta + n) % n;
}
static inline int arrow(unsigned code)
{
    return code == OS_KEY_DOWN || code == OS_KEY_RIGHT ? 1
           : code == OS_KEY_UP || code == OS_KEY_LEFT  ? -1
                                                       : 0;
}
static inline int first_row(int selected, int total, int rows)
{
    if (total <= rows || selected < rows / 2)
        return 0;
    int start = selected - rows / 2;
    return start + rows > total ? total - rows : start;
}
static inline bool valid_utf8(const char *p, size_t n)
{
    const char *end = p + n;
    while (p < end) {
        const char *before = p;
        uint32_t u = gfx_utf8(&p, end);
        if (!u || (u == 0xfffd && p == before + 1) ||
            (u < 32 && u != '\n' && u != '\t' && u != '\r'))
            return false;
    }
    return true;
}
static inline int lower(int ch)
{
    return ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;
}
/* For searching: the case of Latin and Cyrillic does not count, and ё is е. */
static inline uint32_t folded(uint32_t c)
{
    if (c >= 0x410 && c <= 0x42f)
        return c + 32;
    return c == 0x401 || c == 0x451 ? 0x435 : (uint32_t)lower((int)c);
}
static inline bool contains(const char *t, const char *term)
{
    const char *end = t + strlen(t), *term_end = term + strlen(term);
    for (;; gfx_utf8(&t, end)) {
        const char *a = t, *b = term;
        bool same = true;
        while (same && b < term_end)
            same = folded(gfx_utf8(&a, end)) == folded(gfx_utf8(&b, term_end));
        if (same)
            return true;
        if (t == end)
            return false;
    }
}
static inline void copy_text(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
        while (n && ((unsigned char)src[n] & 0xc0) == 0x80)
            n--;
    }
    memmove(dst, src, n);
    dst[n] = 0;
}
static inline const char *next_char(const char *t)
{
    if (*t)
        do {
            t++;
        } while (((unsigned char)*t & 0xc0) == 0x80);
    return t;
}
static inline bool edit(char *buf, size_t room, const os_key_t *k, bool multiline)
{
    size_t n = strlen(buf);
    if (k->code == OS_KEY_BACKSPACE) {
        if (n)
            do {
                n--;
            } while (n && ((unsigned char)buf[n] & 0xc0) == 0x80);
        buf[n] = 0;
        return true;
    }
    char bytes[3];
    size_t len = os_key_text(k, bytes);
    if (multiline && k->code == OS_KEY_ENTER) {
        bytes[0] = '\n';
        len = 1;
    }
    if (!len || n + len >= room)
        return false;
    memcpy(buf + n, bytes, len);
    buf[n + len] = 0;
    return true;
}
static inline void field(gfx_surface_t *s, int x, int y, const char *t, int space, unsigned fg,
                         bool cursor)
{
    while (*t && width(t, Row) > space - 3)
        t = next_char(t);
    int w = fit(x, y, t, Row, fg, space);
    if (cursor)
        fill(s, x + w + 1, y - 14, 2, 18, fg);
}
/* Consume one line including a hard newline. Preserve all characters of a long word. */
static inline size_t line_bytes(const char *p, os_font_t f, int room)
{
    size_t n = strcspn(p, "\n"), take = gfx_text_fit(os_font(f), p, n, 0, room);
    if (take == n)
        return n;
    if (!take)
        return (size_t)(next_char(p) - p);
    if (p[take] != ' ') {
        size_t at = take;
        while (at && p[at - 1] != ' ')
            at--;
        if (at)
            return at - 1;
    }
    return take;
}
static inline const char *line_next(const char *t, size_t n)
{
    t += n;
    return *t == '\n' || *t == ' ' ? t + 1 : t;
}
/* Returns true when there is more below. Negative skip keeps the cursor visible. */
static inline bool paragraph(gfx_surface_t *s, const char *t, int y, int rows, int skip,
                             os_font_t font, unsigned col, bool cursor)
{
    if (skip < 0) {
        int total = 1;
        const char *p = t;
        while (*p) {
            size_t n = line_bytes(p, font, 213);
            if (!p[n])
                break;
            p = line_next(p, n);
            total++;
        }
        skip = total > rows ? total - rows : 0;
    }
    const gfx_style_t st = {os_font(font), GFX_LEFT, 0, ink(col)};
    for (int i = -skip; i < rows; i++) {
        size_t n = line_bytes(t, font, cursor ? 213 : 216);
        if (i >= 0) {
            int x = gfx_text(s, 12, y, t, n, &st);
            if (cursor && !t[n])
                fill(s, 13 + x, y - 14, 2, 18, 0x0b57d0);
            y += 19;
        }
        if (!t[n])
            return false;
        t = line_next(t, n);
    }
    return *t != 0;
}
static inline void erase(void *data, size_t n)
{
    volatile unsigned char *p = data;
    while (n--)
        *p++ = 0;
}
