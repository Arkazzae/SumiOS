#include "ui/setup.h"

#include "draw.h"
#include "gfx/number.h"

enum { FIELD_X = 38, FIELD_W = 184 };

static void title(gfx_surface_t *s, const ui_status_t *status, const char *text)
{
    gfx_style_t style = ui_style(UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    label(s, 12, 22, text, ui_status_room(status) + 8, &style);
    ui_status(s, status);
}

static void lines(gfx_surface_t *s, int y, const char *line, const char *note, bool alert)
{
    gfx_style_t first = ui_style(UI_FONT_VALUE, alert ? UI_FOCUS : UI_STATUS, GFX_LEFT);
    gfx_style_t second = ui_style(UI_FONT_VALUE, UI_SECONDARY, GFX_LEFT);
    label(s, 12, y, line, 216, &first);
    label(s, 12, y + 18, note, 216, &second);
}

void ui_field(gfx_surface_t *s, const ui_field_t *f)
{
    title(s, &f->status, f->title);
    if (!f->icon) {
        lines(s, 52, f->line, f->note, f->alert);
        return;
    }
    box(s, GFX_FX(8), GFX_FX(36), GFX_FX(224), GFX_FX(34), GFX_FX(11), UI_CARD);
    gfx_icon(s, f->icon, GFX_FX(24), GFX_FX(53), GFX_FX(15), level(UI_SECONDARY));
    size_t len = strlen(f->text);
    int x = FIELD_X;
    if (len) {
        /* Moved left as far as it takes to show the cursor. */
        int before = gfx_text_width(UI_FONT_APP, f->text, f->cursor, 0);
        int shift = max(before - (FIELD_W - 3), 0);
        gfx_style_t text = ui_style(UI_FONT_APP, UI_FOCUS, GFX_LEFT);
        gfx_rect_t clip = s->clip;
        /* Within what may be drawn already: a view can come a few columns at a time. */
        int left = max(clip.x, FIELD_X), right = min(clip.x + clip.w, FIELD_X + FIELD_W);
        int top = max(clip.y, 36), bottom = min(clip.y + clip.h, 36 + 34);
        s->clip = (gfx_rect_t){(int16_t)left, (int16_t)top, (int16_t)max(0, right - left), (int16_t)max(0, bottom - top)};
        gfx_text(s, FIELD_X - shift, 59, f->text, len, &text);
        s->clip = clip;
        x += before - shift;
    } else {
        gfx_style_t hint = ui_style(UI_FONT_APP, UI_HINT, GFX_LEFT);
        label(s, FIELD_X + 3, 59, f->hint, FIELD_W - 3, &hint);
    }
    box(s, GFX_FX(x + 1), GFX_FX(45), GFX_FX(2), GFX_FX(17), 0, UI_FOCUS);
    lines(s, 91, f->line, f->note, f->alert);
}

/* A box with its text centred on `cx`, white when selected. */
static void part(gfx_surface_t *s, int x, int y, int w, int h, int radius, const char *text,
                 bool on, const gfx_style_t *style, int cx, int baseline)
{
    gfx_style_t st = *style;
    st.ink = level(on ? UI_BACKGROUND : UI_FOCUS);
    box(s, GFX_FX(x), GFX_FX(y), GFX_FX(w), GFX_FX(h), GFX_FX(radius), on ? UI_FOCUS : UI_CARD);
    label(s, cx, baseline, text, w - 8, &st);
}

static char *two(char out[3], unsigned v)
{
    out[0] = (char)('0' + v / 10 % 10);
    out[1] = (char)('0' + v % 10);
    out[2] = 0;
    return out;
}

void ui_clock(gfx_surface_t *s, const ui_clock_t *c)
{
    char hour[3], minute[3], day[3], year[5];
    title(s, &c->status, c->title);
    gfx_style_t big = ui_style(UI_FONT_CLOCK_LIVE, UI_FOCUS, GFX_CENTER);
    big.track = UI_TRACK_CLOCK_LIVE;
    /* The tracked digits look centred one pixel left of the middle. */
    part(s, 46, 34, 68, 50, 13, two(hour, c->hour), c->selected == 0, &big, 79, 75);
    part(s, 126, 34, 68, 50, 13, two(minute, c->minute), c->selected == 1, &big, 159, 75);
    gfx_style_t colon = ui_style(UI_FONT_CLOCK_LIVE, UI_SECONDARY, GFX_CENTER);
    gfx_text(s, 120, 72, ":", 1, &colon);

    /* The month is as wide as the widest name, so that the row stands still. */
    gfx_style_t small = ui_style(UI_FONT_ROW_FOCUS, UI_FOCUS, GFX_CENTER);
    int month_w = 94;
    for (int i = 0; i < 12; i++)
        month_w = max(
            month_w, gfx_text_width(UI_FONT_ROW_FOCUS, c->months[i], strlen(c->months[i]), 0) + 16);
    int x = 120 - (40 + 4 + month_w + 4 + 54) / 2;
    if (c->day >= 10)
        two(day, c->day);
    else
        day[0] = (char)('0' + c->day), day[1] = 0;
    part(s, x, 94, 40, 28, 10, day, c->selected == 2, &small, x + 20, 113);
    part(s, x + 44, 94, month_w, 28, 10, c->months[(c->month + 11) % 12], c->selected == 3, &small,
         x + 44 + month_w / 2, 113);
    two(year, (unsigned)c->year / 100);
    two(year + 2, (unsigned)c->year);
    part(s, x + 48 + month_w, 94, 54, 28, 10, year, c->selected == 4, &small, x + 75 + month_w,
         113);
}

void ui_keys(gfx_surface_t *s, const ui_keys_t *k)
{
    title(s, &k->status, k->title);
    gfx_style_t cap = ui_style(UI_FONT_STATUS, UI_FOCUS, GFX_CENTER);
    gfx_style_t meaning = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_LEFT);
    bool four = k->keys[3] != NULL;
    int h = four ? 16 : 20;
    for (int i = 0; i < 3 + four; i++) {
        int y = four ? 30 + 18 * i : 32 + 23 * i;
        int w = max(gfx_text_width(UI_FONT_STATUS, k->keys[i], strlen(k->keys[i]), 0) + 14, 34);
        int x = max(64, 12 + w + 10);
        box(s, GFX_FX(12), GFX_FX(y), GFX_FX(w), GFX_FX(h), GFX_FX(6), UI_SHEET);
        label(s, 12 + w / 2, y + h / 2 + 4, k->keys[i], w, &cap);
        label(s, x, y + h / 2 + 5, k->meanings[i], 228 - x, &meaning);
    }
    gfx_style_t button = ui_style(UI_FONT_ROW_FOCUS, UI_BACKGROUND, GFX_CENTER);
    box(s, GFX_FX(8), GFX_FX(104), GFX_FX(224), GFX_FX(27), GFX_FX(10), UI_FOCUS);
    label(s, 120, 122, k->button, 208, &button);
}

void ui_portal(gfx_surface_t *s, const ui_portal_t *p)
{
    title(s, &p->status, p->title);
    if (!p->code) {
        lines(s, 52, p->line, p->note, p->alert);
        return;
    }
    uint32_t rows[UI_QR];
    const bool drawn = p->link && ui_qr(rows, p->link);
    if (drawn) {
        enum { SIDE = 4, QUIET = 8, X = 134, Y = 30 };
        box(s, GFX_FX(X), GFX_FX(Y), GFX_FX(UI_QR * SIDE + 2 * QUIET), GFX_FX(UI_QR * SIDE + 2 * QUIET), 0, UI_FOCUS);
        for (int y = 0; y < UI_QR; y++)
            for (int x = 0; x < UI_QR; x++)
                if (rows[y] >> x & 1)
                    gfx_rect(s, X + QUIET + x * SIDE, Y + QUIET + y * SIDE, SIDE, SIDE, level(UI_BACKGROUND));
    }
    gfx_number(s, drawn ? GFX_FX(12) : GFX_FX(120), GFX_FX(56), p->code,
               &(gfx_number_style_t){drawn ? GFX_FX(27) : GFX_FX(34), drawn ? GFX_LEFT : GFX_CENTER, true, level(UI_FOCUS)});
    gfx_style_t address = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_LEFT);
    gfx_style_t note = ui_style(UI_FONT_VALUE, UI_SECONDARY, GFX_LEFT);
    int y = 91;
    for (int i = 0; i < 2; i++) {
        if (p->addresses[i]) {
            label(s, 12, y, p->addresses[i], drawn ? 118 : 216, &address);
            y += 18;
        }
    }
    if (!drawn)
        label(s, 12, y, p->note, 216, &note);
}

void ui_code(gfx_surface_t *s, const ui_code_t *c)
{
    title(s, &c->status, c->title);
    if (c->code)
        gfx_number(s, GFX_FX(120), GFX_FX(78), c->code,
                   &(gfx_number_style_t){GFX_FX(48), GFX_CENTER, true, level(UI_FOCUS)});
    lines(s, 106, c->line, c->note, c->alert);
}
