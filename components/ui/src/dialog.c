#include "ui/dialog.h"

#include "draw.h"

enum { W_MIN = 184, W_MAX = 232, H_MIN = 101, LINE = 17, LINES = 3, PAD = 12, TITLE_PAD = 11 };

typedef struct {
    int x, y, w, h;
    const char *line[LINES];
    size_t len[LINES];
    int lines;
} layout_t;

/* Breaks after the last space that fits. A word wider than the line is cut. The last line ends
 * with an ellipsis when the text goes on. */
static void wrap(const char *text, int width, layout_t *l)
{
    const char *p = text, *end = text ? text + strlen(text) : NULL;
    for (l->lines = 0; p && p < end && l->lines < LINES; l->lines++) {
        size_t n = gfx_text_fit(UI_FONT_VALUE, p, (size_t)(end - p), 0, width);
        if (p + n < end && l->lines < LINES - 1) {
            size_t k = n;
            while (k && p[k] != ' ')
                k--;
            n = k ? k : n;
        } else if (p + n < end) {
            n = (size_t)(end - p);
        }
        l->line[l->lines] = p;
        l->len[l->lines] = n;
        for (p += n; p < end && *p == ' ';)
            p++;
    }
}

static layout_t layout(const ui_dialog_t *d)
{
    layout_t l;
    int title = d->title ? gfx_text_width(UI_FONT_APP, d->title, strlen(d->title), 0) : 0;
    l.w = min(max(W_MIN, (title + 2 * TITLE_PAD + 1) & ~1), W_MAX);
    wrap(d->body, l.w - 2 * PAD, &l);
    l.h = H_MIN + LINE * max(l.lines - 1, 0);
    l.x = (GFX_W - l.w) / 2;
    l.y = (GFX_H - l.h) / 2;
    return l;
}

gfx_round_t ui_dialog_sheet(const ui_dialog_t *dialog)
{
    layout_t l = layout(dialog);
    return (gfx_round_t){GFX_FX(l.x), GFX_FX(l.y), GFX_FX(l.w), GFX_FX(l.h), GFX_FX(18)};
}

void ui_dialog(gfx_surface_t *s, const ui_dialog_t *dialog)
{
    layout_t l = layout(dialog);
    gfx_style_t title = ui_style(UI_FONT_APP, UI_FOCUS, GFX_CENTER);
    gfx_style_t body = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_CENTER);
    box(s, GFX_FX(l.x), GFX_FX(l.y), GFX_FX(l.w), GFX_FX(l.h), GFX_FX(18), UI_SHEET);
    label(s, 120, l.y + 25, dialog->title, l.w - 2 * TITLE_PAD, &title);
    for (int i = 0; i < l.lines; i++) {
        int y = l.y + 44 + LINE * i;
        if (i == LINES - 1)
            gfx_text_ellipsis(s, 120, y, l.line[i], l.len[i], l.w - 2 * PAD, &body);
        else
            gfx_text(s, 120, y, l.line[i], l.len[i], &body);
    }

    /* The selected choice is white and 2 px larger on every side. */
    int count = dialog->choices[1] ? 2 : 1;
    int bw = (l.w - 12 - 8 * count) / count, by = l.y + l.h - 42;
    for (int i = 0; i < count; i++) {
        bool on = i == dialog->selected;
        int bx = l.x + 10 + i * (bw + 8);
        unsigned ink = on ? UI_BACKGROUND : UI_FOCUS;
        gfx_style_t choice = ui_style(UI_FONT_VALUE_STRONG, ink, GFX_CENTER);
        if (on)
            box(s, GFX_FX(bx - 2), GFX_FX(by - 2), GFX_FX(bw + 4), GFX_FX(35), GFX_FX(12),
                UI_FOCUS);
        else
            box(s, GFX_FX(bx), GFX_FX(by), GFX_FX(bw), GFX_FX(31), GFX_FX(11), UI_BUTTON);
        label(s, bx + bw / 2, by + 21, dialog->choices[i], bw - 8, &choice);
    }
}
