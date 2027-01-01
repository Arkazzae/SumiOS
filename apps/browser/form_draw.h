/* Forms on the page and the screens for forms and cookies. Included by app.c after paint.h. */
#pragma once
#pragma GCC push_options
#pragma GCC optimize("Os")

/* ---- On the page ---- */

typedef struct {
    uint16_t paper, ink, faint, edge;
} tint_t;

/* The colours of a field or a button on `ground`. Those that the site gave it count, and without
 * any it gets some that fit the page. Words on it stand out as much as css_look() asks of the page.
 */
static tint_t form_tint(uint16_t ground, const css_look_t *look, bool button)
{
    uint16_t white = rgb(WHITE), pen = clear_on(ground);
    tint_t t = {.paper = white, .ink = pen, .edge = css_blend(ground, pen, 1, 2)};
    if (look && look->paper != ground) {
        t.paper = look->paper;
        t.ink = look->ink;
    } else if (button || pen == white) {
        t.paper = css_blend(ground, pen, 1, button ? 6 : 10);
        if (css_contrast(t.ink, t.paper) < 4.5f)
            t.paper = css_blend(ground, pen == white ? rgb(BLACK) : white, 1, 3);
    }
    if (css_contrast(t.edge, ground) < 2.5f)
        t.edge = css_blend(ground, pen, 3, 4);
    t.faint = css_blend(t.paper, t.ink, 3, 5);
    if (css_contrast(t.faint, t.paper) < 3)
        t.faint = t.ink;
    return t;
}

/* A box or a button of several, 12 px. `sign` is the tick in it. */
static void tick(gfx_surface_t *s, double x, double y, bool on, bool round, uint16_t edge,
                 uint16_t paper, uint16_t sign)
{
    if (round) {
        circle(s, x + 6, y + 6, 6, in_full(edge));
        circle(s, x + 6, y + 6, on ? 2.6 : 4.8, in_full(on ? sign : paper));
        return;
    }
    chip(s, x, y, 12, 12, 3, edge);
    if (on) {
        line(s, x + 2.8, y + 6.2, x + 5, y + 8.6, 1.6, in_full(sign));
        line(s, x + 5, y + 8.6, x + 9.2, y + 3.6, 1.6, in_full(sign));
    } else
        chip(s, x + 1.2, y + 1.2, 9.6, 9.6, 2, paper);
}

static void white_tick(gfx_surface_t *s, double x, double y, bool on, bool round)
{
    uint16_t white = rgb(WHITE);
    tick(s, x, y, on, round, on ? rgb(LINK) : rgb(0x6b7178), white, white);
}

/* What is under the selected control, as with a link. */
static void form_frame(gfx_surface_t *s, int x, int y, int w, int h, double r, uint16_t ground)
{
    if (css_contrast(rgb(LINK), ground) < 3)
        chip(s, x - 1, y - 1, w + 2, h + 2, r + 1, rgb(WHITE));
    chip(s, x, y, w, h, r, rgb(LINK));
}

/* Draw the control that `text` is. False when it is none. `look` is NULL on a page without colours
 * of its own. */
static bool form_draw(gfx_surface_t *s, const char *text, int n, int x, int y, bool on,
                      os_font_t font, uint16_t ground, const css_look_t *look)
{
    int mark = (unsigned char)*text, w = text_width(font, text, n);
    uint16_t white = rgb(WHITE), blue = rgb(LINK);
    if (n < 1 || control_bytes(text) != n)
        return false;
    if (mark >= IS_OFF && mark <= IS_CHOSEN) {
        bool set = mark == IS_ON || mark == IS_CHOSEN, round = mark >= IS_RADIO;
        uint16_t pen = clear_on(ground);
        /* Blue on blue says nothing. */
        uint16_t full = css_contrast(blue, ground) < 2 ? pen : blue;
        if (on) {
            form_frame(s, x - 2, y, 16, ROW_H, 4, ground);
            tick(s, x, y + 2, set, round, white, white, blue);
        } else
            tick(s, x, y + 2, set, round, set ? full : css_blend(ground, pen, 3, 5), ground,
                 clear_on(full));
        return true;
    }
    bool button = mark == IS_BUTTON;
    tint_t t = form_tint(ground, look, button);
    double edge = on ? 1.6 : 1;
    if (button) {
        if (on)
            form_frame(s, x, y, w, ROW_H, 5, ground);
        else {
            /* A button in nearly the colour of the page has an edge. */
            bool bare = css_contrast(t.paper, ground) < 1.3f;
            chip(s, x, y, w, ROW_H, 5, bare ? t.edge : t.paper);
            if (bare)
                chip(s, x + 1, y + 1, w - 2, ROW_H - 2, 4, t.paper);
        }
        const gfx_style_t style = {os_font(font), GFX_LEFT, 0, shade(on ? white : t.ink)};
        gfx_text(s, x + BUTTON_PAD, y + 13, text + 1, n > 2 ? n - 2 : 0, &style);
        return true;
    }
    char shown[sizeof((web_row_t *)0)->text];
    int from = n < 1 + DIGITS ? n : 1 + DIGITS;
    snprintf(shown, sizeof shown, "%.*s", n - from, text + from);
    if (on)
        form_frame(s, x, y, w, ROW_H - 1, 4, ground);
    else
        chip(s, x, y, w, ROW_H - 1, 4, t.edge);
    chip(s, x + edge, y + edge, w - 2 * edge, ROW_H - 1 - 2 * edge, 3, t.paper);
    fit(x + 7, y + 12, shown, Caption, in_full(mark == HAS_HINT ? t.faint : t.ink),
        w - (mark == HAS_LIST ? 30 : 14));
    if (mark == HAS_LIST)
        tri(s, x + w - 15, y + 6, x + w - 7, y + 6, x + w - 11, y + 11, in_full(t.ink));
    return true;
}

/* Where the selected link or button leads, for the bar. A field leads nowhere. */
static const char *form_leads(const char *target, char out[ADDRESS])
{
    if (!is_record(target))
        return target;
    part_t action = *target == BUTTON ? record_text(target, 0) : (part_t){"", 0};
    memcpy(out, action.p, action.n);
    out[action.n] = 0;
    return out;
}

/* The key for the cookies of the site. It ends at `x`. */
static void cookie_sign(gfx_surface_t *s, int x)
{
    words(s, x - 20, 14, "K", 1, Caption, MUTED);
    circle(s, x - 4, 10, 5.6, MUTED);
    circle(s, x - 6, 8.6, 1, BLACK);
    circle(s, x - 2.6, 7.6, 1, BLACK);
    circle(s, x - 3.6, 12, 1, BLACK);
}

/* ---- Screens ---- */

static void white_screen(const browser_t *b, gfx_surface_t *s)
{
    clear(s, PAPER);
    fill(s, 0, 0, GFX_W, BAR, BLACK);
    bar(s, b->depth ? b->now.url : "", b->depth && b->now.search, NULL, 220);
}

static void edit_view(browser_t *b, gfx_surface_t *s)
{
    char kind = *b->target;
    const char *text = b->work.form.text;
    white_screen(b, s);
    fit(LEFT + 2, BAR + 16, b->work.form.says, Caption, QUIET, 216);
    if (kind == AREA) {
        box(s, LEFT - 4, BAR + 21, 228, 70, 5, LINK);
        box(s, LEFT - 2, BAR + 23, 224, 66, 4, WHITE);
        paragraph(s, text, BAR + 38, 3, -1, Small, INK, true);
    } else {
        char dots[3 * 24 + 1] = "";
        if (kind == SECRET && !b->work.form.shows) {
            int n = 0;
            for (const char *p = text; *p; p = next_char(p))
                n++;
            for (int i = 0; i < n && i < 24; i++)
                strcat(dots, "•");
            text = dots;
        }
        box(s, LEFT - 2, BAR + 24, 224, 30, 7, LINK);
        box(s, LEFT, BAR + 26, 220, 26, 5, WHITE);
        field(s, LEFT + 7, BAR + 44, text, 206, INK, true);
    }
    fit(LEFT + 2, 126, kind == AREA ? T(AREA_KEYS) : T(EDIT_KEYS), Caption, QUIET, 110);
    if (kind == SECRET)
        label(s, 228, 126, T(SHOW_KEY), Caption, QUIET, GFX_RIGHT, 104);
}

static void pick_view(browser_t *b, gfx_surface_t *s)
{
    enum { PICKS = 5, HIGH = 20 };
    int count = b->work.form.options, chosen = b->work.form.chosen,
        top = first_row(chosen, count, PICKS);
    bool many = b->target[1] & MANY;
    white_screen(b, s);
    for (int i = top; i < count && i < top + PICKS; i++) {
        char text[64];
        bool on;
        int y = BAR + 6 + (i - top) * HIGH;
        bool off = pick_line(b, i, text, &on)[1] & OFF;
        if (i == chosen)
            box(s, LEFT - 4, y, 222, HIGH - 1, 5, 0xa9c7ff);
        white_tick(s, LEFT + 1, y + 3, on, !many);
        fit(LEFT + 20, y + 14, text, Small, off ? 0x8d949c : INK, 192);
    }
    if (count > PICKS) {
        int room = GFX_H - BAR - 12, size = room * PICKS / count;
        size = size < 8 ? 8 : size;
        box(s, 235, BAR + 6 + top * (room - size) / (count - PICKS), 2, size, 1, 0xa6abb1);
    }
}

/* The whole name of a long host may not fit, so the part that says whose it is comes first. */
static void ask_view(browser_t *b, gfx_surface_t *s)
{
    part_t host = host_of(b->loading.url), site = site_of(host);
    char text[ADDRESS];
    int y = BAR + 44;
    white_screen(b, s);
    fit(LEFT, BAR + 20, b->elsewhere ? T(ASK_HOST) : T(ASK_AGAIN), Small, QUIET, 220);
    snprintf(text, sizeof text, "%.*s", (int)site.n, site.p);
    for (const char *p = text; *p && y < 110; y += 20) {
        size_t n = gfx_text_fit(os_font(Medium), p, strlen(p), 0, 220);
        words(s, LEFT, y, p, (int)n, Medium, INK);
        p += n ? n : strlen(p);
    }
    if (host.n > site.n) {
        snprintf(text, sizeof text, "%.*s", (int)host.n, host.p);
        fit(LEFT, y, text, Small, QUIET, 220);
    }
    fit(LEFT, 126, T(ASK_KEYS), Caption, QUIET, 220);
}

static void cookie_view(browser_t *b, gfx_surface_t *s)
{
    const char *const says[] = {T(KEEP_SITE), T(FORGET_SITE), T(FORGET_ALL)};
    char text[ADDRESS];
    int first = KEEP_SITE;
    white_screen(b, s);
    fit(LEFT, BAR + 18, T(COOKIES), Medium, INK, 120);
    if (b->was_home)
        first = FORGET_ALL;
    else {
        part_t site = site_of(host_of(b->now.url));
        snprintf(text, sizeof text, "%.*s  %d", (int)site.n, site.p, jar_count(&b->jar, site));
        label(s, 228, BAR + 18, text, Small, QUIET, GFX_RIGHT,
              218 - 12 - width(T(COOKIES), Medium));
    }
    for (int i = first, y = BAR + 25; i < COOKIE_ROWS; i++, y += 23) {
        bool on = i == b->work.form.chosen;
        box(s, LEFT - 3, y, 226, 21, 6, on ? LINK : WHITE);
        fit(LEFT + 6, y + 15, says[i], Small, on ? WHITE : INK, 180);
        if (i == KEEP_SITE) {
            box(s, 210, y + 3, 15, 15, 4, WHITE);
            white_tick(s, 211.5, y + 4.5, jar_keeps(&b->jar, site_of(host_of(b->now.url))), false);
        }
    }
    fit(LEFT, 126, T(BACK), Caption, QUIET, 220);
}

/* False for a screen that belongs to app.c. */
static bool form_screen(browser_t *b, gfx_surface_t *s)
{
    if (b->mode == EDIT_VIEW)
        edit_view(b, s);
    else if (b->mode == PICK_VIEW)
        pick_view(b, s);
    else if (b->mode == ASK_VIEW)
        ask_view(b, s);
    else if (b->mode == COOKIE_VIEW)
        cookie_view(b, s);
    else
        return false;
    return true;
}
#pragma GCC pop_options
