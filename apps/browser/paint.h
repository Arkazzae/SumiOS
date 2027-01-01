/* Rows of a page in its own colours. The selected link, the bar and the keys stay those of the
 * browser on any background. */
#pragma once

typedef struct {
    uint16_t link;
    uint8_t from, to, look;
    bool blank;
    int x, w;
} piece_t;
enum { PIECES = 4 * SPANS + 3 }; /* Each part before, between and after spans makes up to three. */
enum { COLOURS_X = 178, COOKIE_W = 30 }; /* The keys for the colours and the cookies of a site. */

/* A control of a form, see form_draw.h. */
static bool form_draw(gfx_surface_t *s, const char *text, int n, int x, int y, bool on,
                      os_font_t font, uint16_t ground, const css_look_t *look);

static bool looks_read(const web_page_t *p, css_look_t look[CSS_LOOKS])
{
    size_t bytes = CSS_LOOKS * sizeof *look;
    return p->links >= bytes && os_seek(p->file, p->links - bytes) &&
           os_read(p->file, look, bytes) == bytes;
}

/* Where the rows of the screen are. What is left of the height goes between the blocks. Returns
 * the room between two of them. */
static int place_rows(const browser_t *b, int at[VISIBLE])
{
    int blocks = 0, y = BAR + 3;
    for (int i = 1; i < b->visible; i++)
        blocks += b->row[i].start || b->row[i].ruled;
    int gap = blocks > 2 ? 9 / blocks : 4;
    for (int i = 0; i < b->visible; i++, y += ROW_H) {
        if (i && (b->row[i].start || b->row[i].ruled))
            y += gap;
        at[i] = y;
    }
    return gap;
}

static gfx_ink_t shade(uint16_t v)
{
    return (gfx_ink_t){v, 255};
}

static unsigned in_full(uint16_t v)
{
    int part[3];
    css_parts(v, part);
    return (unsigned)(part[0] << 16 | part[1] << 8 | part[2]);
}

static void chip(gfx_surface_t *s, double x, double y, double w, double h, double r, uint16_t v)
{
    const gfx_round_t shape = {FX(x), FX(y), FX(w), FX(h), FX(r)};
    gfx_round(s, &shape, shade(v));
}

/* Black or white, whichever stands out. */
static uint16_t clear_on(uint16_t paper)
{
    uint16_t black = rgb(INK), white = rgb(WHITE);
    return css_contrast(black, paper) > css_contrast(white, paper) ? black : white;
}

/* The row from left to right, in parts of one look. Returns how many. */
static int pieces(const web_row_t *r, const css_look_t *looks, piece_t piece[PIECES])
{
    int before = r->left ? r->left : inset(r->style, r->item);
    int n = 0, at = 0, size = (int)strlen(r->text), x = LEFT + before, start = x;
    for (int i = r->picture ? 1 : 0; i <= r->spans; i++) {
        const web_span_t *span = &r->span[i];
        int from = i < r->spans ? span->from : size;
        if (from > at) {
            /* A space between two links has no colours, and one within a link has those of it. */
            bool blank = from - at == (int)strspn(r->text + at, " ");
            bool within = at && i < r->spans && span->link && span->link == span[-1].link;
            int first = at, last = from;
            if (!blank && !within) {
                /* Nor has one at an end of words with a background of their own. */
                const uint8_t *tone = &r->tone[i];
                uint16_t paper = looks[r->look].paper;
                while (at && r->text[first] == ' ' && looks[tone[-1]].paper != paper)
                    first++;
                while (i < r->spans && r->text[last - 1] == ' ' && looks[*tone].paper != paper)
                    last--;
            }
            if (first > at)
                piece[n++] = (piece_t){
                    .from = (uint8_t)at, .to = (uint8_t)first, .blank = true, .look = r->look};
            piece[n++] = (piece_t){.link = within ? span->link : 0,
                                   .from = (uint8_t)first,
                                   .to = (uint8_t)last,
                                   .blank = blank && !within,
                                   .look = within ? r->tone[i] : r->look};
            if (from > last)
                piece[n++] = (piece_t){
                    .from = (uint8_t)last, .to = (uint8_t)from, .blank = true, .look = r->look};
        }
        if (i == r->spans)
            break;
        piece[n++] =
            (piece_t){.link = span->link, .from = span->from, .to = span->to, .look = r->tone[i]};
        at = span->to;
    }
    for (int i = 0; i < n; i++) {
        piece_t *p = &piece[i];
        p->x = x;
        p->w = text_width(look_face(looks[p->look].face % 5), r->text + p->from, p->to - p->from);
        x += p->w;
    }
    int spare = start + LINE_W - before - x;
    int move = spare <= 0 || r->picture              ? 0
               : r->align * CSS_CENTER == CSS_CENTER ? spare / 2
               : r->align                            ? spare
                                                     : 0;
    for (int i = 0; i < n; i++)
        piece[i].x += move;
    return n;
}

static void styled_row(gfx_surface_t *s, const web_row_t *r, const css_look_t *looks, int y,
                       uint16_t selected)
{
    piece_t piece[PIECES];
    int n = pieces(r, looks, piece);
    bool image = r->style == IMAGE_TEXT && r->bullet;
    if (r->bullet && !image) {
        const css_look_t *first = &looks[r->look];
        gfx_circle(s, FX(LEFT + 3), FX(y + 8.5), FX(1.8),
                   shade(first->flags & CSS_LINK ? clear_on(r->ground) : first->ink));
    }
    /* First what lies under the words, and a link of several parts gets one frame. */
    for (int i = 0, k; i < n; i = k) {
        uint16_t link = piece[i].link, paper = looks[piece[i].look].paper;
        bool on = link && link == selected, control = control_bytes(r->text + piece[i].from);
        int end = piece[i].x + piece[i].w;
        for (k = i + 1; k < n && !piece[i].blank && !piece[k].blank; k++) {
            if (control || control_bytes(r->text + piece[k].from))
                break;
            if (on ? piece[k].link != link
                   : (piece[k].link && piece[k].link == selected) ||
                         looks[piece[k].look].paper != paper)
                break;
            end = piece[k].x + piece[k].w;
        }
        if (piece[i].blank || control)
            continue;
        int left = on && image ? LEFT - 1 : piece[i].x;
        if (on) {
            char next = r->text[piece[k - 1].to];
            int w = end - left + (next && next != ' ' ? 2 : 4);
            if (css_contrast(rgb(LINK), r->ground) < 2)
                chip(s, left - 3, y - 1, w + 2, ROW_H + 2, 5, 0xffff);
            chip(s, left - 2, y, w, ROW_H, 4, rgb(LINK));
        } else if (paper != r->ground)
            chip(s, left - 2, y + 1, end - left + 4, ROW_H - 2, 3, paper);
    }
    if (image) {
        bool on = n && piece->link && piece->link == selected;
        uint16_t ink = looks[n ? piece->look : r->look].ink;
        landscape(s, LEFT, y + 3, on ? WHITE : in_full(ink), on ? LINK : in_full(r->ground));
    }
    for (int i = 0; i < n; i++) {
        const piece_t *p = &piece[i];
        const css_look_t *look = &looks[p->look];
        bool on = p->link && p->link == selected;
        os_font_t font = look_face(look->face % 5);
        if (p->blank ||
            form_draw(s, r->text + p->from, p->to - p->from, p->x, y, on, font, r->ground, look))
            continue;
        const gfx_style_t style = {os_font(font), GFX_LEFT, 0, shade(on ? 0xffff : look->ink)};
        gfx_text(s, p->x, y + 13, r->text + p->from, p->to - p->from, &style);
        if (look->flags & CSS_LINE && !on)
            gfx_rect(s, p->x, y + 15, p->w, 1, shade(look->ink));
    }
}

/* What lies under the rows, as far as the screen goes. */
static void draw_grounds(const browser_t *b, gfx_surface_t *s, const css_look_t *looks,
                         const int at[VISIBLE], int gap)
{
    const web_page_t *p = &b->now;
    int edge = BAR, n = b->visible;
    for (int i = 0; i < n; i++) {
        const web_row_t *r = &b->row[i];
        gfx_rect(s, 0, edge, GFX_W, at[i] + ROW_H - edge, shade(r->ground));
        edge = at[i] + ROW_H;
        if (i && r->ruled) {
            uint16_t tone = css_blend(r->ground, clear_on(r->ground), 1, 4);
            gfx_rect(s, LEFT, at[i] - (gap + 1) / 2, LINE_W, 1, shade(tone));
        }
    }
    /* Below the end of the page lies its background. */
    bool last = !n || p->top + n >= p->count;
    gfx_rect(s, 0, edge, GFX_W, GFX_H - edge, shade(last ? looks->paper : b->row[n - 1].ground));
}

/* C changes between the look of the site and the plain one. */
static void look_key(gfx_surface_t *s, bool on)
{
    static const unsigned colours[] = {0xff8a3d, 0x6cc070, 0x5b9bff};
    words(s, COLOURS_X, 14, "C", 1, Caption, MUTED);
    for (int i = 0; i < 3; i++)
        circle(s,
               COLOURS_X + 16 +
                   (i == 1   ? 3.2
                    : i == 2 ? -3.2
                             : 0),
               i ? 12.8 : 7.3, 2.5, on ? colours[i] : MUTED);
}
