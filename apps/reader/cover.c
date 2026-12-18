/* Covers on the screen. A book without a picture gets one made of type: its title and author on
 * a flat colour that the title chooses, so the same book always looks the same. */
#include <string.h>

#include "app.h"

/* Deep colours under light type, none close to the background of the app. */
static const uint8_t palette[][3] = {
    {0x8C, 0x2F, 0x28}, {0x2F, 0x5D, 0x50}, {0x34, 0x50, 0x6E}, {0x7A, 0x5C, 0x1E},
    {0x5B, 0x3A, 0x66}, {0x6E, 0x4A, 0x2F}, {0x3F, 0x5E, 0x2A}, {0x6A, 0x2E, 0x48},
};

colours_t colours(void)
{
    return (colours_t){gfx_rgb(0x14, 0x12, 0x10), gfx_rgb(0xEF, 0xE4, 0xD4),
                       gfx_rgb(0xA8, 0x9B, 0x8A), gfx_rgb(0x44, 0x40, 0x3B),
                       gfx_rgb(0x40, 0x3C, 0x37)};
}

/* Where to end a line that starts at `at`: at a space. A word wider than the line ends it alone,
 * and `cut` says so. */
static size_t line_end(const gfx_style_t *style, const char *text, size_t at, size_t n, int width,
                       bool *cut)
{
    size_t fit = gfx_text_fit(style->font, text + at, n - at, style->track, width);
    size_t end = at + fit;
    *cut = false;
    if (end >= n || text[end] == ' ')
        return end;
    size_t space = end;
    while (space > at && text[space] != ' ')
        space--;
    if (space > at)
        return space;
    *cut = true;
    while (end < n && text[end] != ' ')
        end++;
    return end;
}

/* With two lines left, a break after a comma or a colon reads better, if the rest fits. */
static size_t phrase_end(const gfx_style_t *style, const char *text, size_t at, size_t cut,
                         size_t n, int width)
{
    for (size_t i = cut; i > at + 1; i--) {
        if (text[i] == ' ' && (text[i - 1] == ',' || text[i - 1] == ':') &&
            gfx_text_width(style->font, text + i + 1, n - i - 1, style->track) <= width)
            return i;
    }
    return cut;
}

int draw_wrapped(gfx_surface_t *s, int x, int y, int width, int step, int max_lines,
                 const char *text, const gfx_style_t *style)
{
    size_t n = strlen(text), at = 0;
    int lines = 0;
    while (at < n && lines < max_lines) {
        if (lines == max_lines - 1 ||
            gfx_text_width(style->font, text + at, n - at, style->track) <= width) {
            gfx_text_ellipsis(s, x, y + lines * step, text + at, n - at, width, style);
            return lines + 1;
        }
        bool too_wide;
        size_t cut = line_end(style, text, at, n, width, &too_wide);
        if (too_wide) {
            gfx_text_ellipsis(s, x, y + lines * step, text + at, cut - at, width, style);
        } else {
            if (lines == max_lines - 2)
                cut = phrase_end(style, text, at, cut, n, width);
            gfx_text(s, x, y + lines * step, text + at, cut - at, style);
        }
        lines++;
        at = cut;
        while (at < n && text[at] == ' ')
            at++;
    }
    return lines;
}

/* Whether every word of the title fits a line at 14 px. */
static bool words_fit(const char *title, int width)
{
    const gfx_font_t *font = os_font(OS_FONT_14_BOLD);
    for (const char *p = title; *p;) {
        size_t n = strcspn(p, " ");
        if (gfx_text_width(font, p, n, 0) > width)
            return false;
        p += n;
        p += strspn(p, " ");
    }
    return true;
}

static void made_cover(gfx_surface_t *s, int x, int y, int w, int h, int radius, const char *title,
                       const char *author)
{
    const uint8_t *c = palette[hash(title, strlen(title), HASH_START) % 8];
    colours_t k = colours();
    bool large = w >= 60;
    int pad = large ? 7 : 3;
    gfx_round_t r = {GFX_FX(x), GFX_FX(y), GFX_FX(w), GFX_FX(h), GFX_FX(radius)};
    gfx_round(s, &r, (gfx_ink_t){gfx_rgb(c[0], c[1], c[2]), 255});
    gfx_rect_t inside = {(int16_t)(x + pad), (int16_t)y, (int16_t)(w - 2 * pad), (int16_t)h};
    gfx_surface_clip(s, &inside);
    gfx_style_t big = {os_font(!large                          ? OS_FONT_12
                               : words_fit(title, w - 2 * pad) ? OS_FONT_14_BOLD
                                                               : OS_FONT_12_BOLD),
                       GFX_LEFT,
                       0,
                       {k.ink, 255}};
    gfx_style_t small = {os_font(OS_FONT_12), GFX_LEFT, 0, {k.ink, 200}};
    draw_wrapped(s, x + pad, y + pad + (large ? 13 : 11), w - 2 * pad, large ? 17 : 14,
                 large ? 4 : 3, title, &big);
    if (large && author[0])
        gfx_text_ellipsis(s, x + pad, y + h - pad - 2, author, strlen(author), w - 2 * pad, &small);
    gfx_surface_clip(s, NULL);
}

/* The picture from the book, a row at a time through the buffer of a row. */
static bool picture(app_t *a, gfx_surface_t *s, uint32_t book, int x, int y, int w, int h,
                    int radius)
{
    char path[PATH_MAX_];
    cache_path(path, book, cover_name(w));
    os_file_t *f = os_open(path, OS_READ);
    if (!f)
        return false;
    gfx_rect_t all = s->clip;
    gfx_image_t im = {a->row, (int16_t)w, (int16_t)h, 0};
    bool ok = true;
    for (int r = 0; r < h && ok; r++) {
        ok = os_read(f, a->row, (size_t)w * 2) == (size_t)w * 2;
        int top = y + r;
        if (!ok || top < all.y || top >= all.y + all.h)
            continue;
        gfx_rect_t one = {all.x, (int16_t)top, all.w, 1};
        gfx_surface_clip(s, &one);
        gfx_image(s, &im, x, y, GFX_FX(radius));
    }
    gfx_surface_clip(s, &all);
    os_close(f);
    return ok;
}

void draw_cover(app_t *a, gfx_surface_t *s, uint32_t book, const info_t *info, const char *name,
                int x, int y, int w, int h, int radius)
{
    char title[TITLE_MAX];
    if (info && info->cover == COVER_MADE && picture(a, s, book, x, y, w, h, radius))
        return;
    if (info && info->title[0]) {
        made_cover(s, x, y, w, h, radius, info->title, info->author);
        return;
    }
    title_from_name(title, sizeof title, name);
    made_cover(s, x, y, w, h, radius, title, "");
}
