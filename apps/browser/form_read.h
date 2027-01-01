/* Forms of a page while it is read: each control becomes a record among the links (form.h) and a
 * place in a row that leads to it. Included by html.h, which has the rest of the page.
 *
 * A page is read several times, for its names, its rules and its rows, and again in another look.
 * Only the rows have controls. What the style of the page hides is left out of them, but not out of
 * what is sent, because sites set traps for programs that fill in everything. */
#pragma once
/* Small rather than fast: this runs for a tag or a key. The loops over every byte are in scan.c. */
#pragma GCC push_options
#pragma GCC optimize("Os")

enum { CONTROL_MOST = ADDRESS - 1, HINT = 48, BUTTON_WIDE = 150 };
/* A control counts as so many letters when a page looks empty. */
enum { CONTROL_WORTH = 64 };

/* Tags that form_tag() takes care of. */
static bool form_knows(int tag)
{
    return tag == TAG_FORM || tag == TAG_OPTION || (tag >= TAG_BUTTON && tag < TAGS);
}

/* A tag that only parts or paints the words of a control. */
static bool form_around(const html_t *p, int tag)
{
    return p->form.catches && !form_knows(tag);
}

/* Whether the tag being read, as far as it came, is one of them. */
static bool form_begins(const html_t *p)
{
    static const char first[][3] = {"fo", "in", "bu", "se", "op", "te"};
    unsigned i = 0;
    while (i < sizeof first / sizeof *first && !starts(p->tag, first[i]))
        i++;
    return p->tag_size > 2 && i < sizeof first / sizeof *first &&
           form_knows(tag_number(p->tag, strcspn(p->tag, BLANK "/")));
}

/* Something here would be sent wrongly or not at all, so the form is not sent. */
static void form_stop(html_t *p, int why)
{
    char *form = p->form.link ? p->links + p->form.link - 1 : NULL;
    if (form && !(form[1] >> 2 & 7))
        form[1] |= (char)(why << 2);
}

/* ---- Attributes ---- */

/* Decode in place. Control characters go, except for the end of a line. */
static size_t form_clean(char *s, size_t n)
{
    const char *p = s, *end = s + n;
    char *out = s;
    while (p < end) {
        unsigned char c = (unsigned char)*p;
        const char *stop = c == '&' ? scan_byte(p, end - p > 12 ? p + 12 : end, ';') : end;
        if (stop < end && *stop == ';') {
            char name[12] = "", *rest;
            memcpy(name, p + 1, (size_t)(stop - p - 1));
            unsigned v = entity(name);
            if (!v && name[0] == '#' && name[1]) {
                bool hex = lower(name[1]) == 'x';
                v = (unsigned)strtoul(name + 1 + hex, &rest, hex ? 16 : 10);
                v = *rest || (v != '\t' && v != '\n' && v != '\r') ? 0 : v;
            }
            if (v) {
                char bytes[4];
                int k = encode_utf8(bytes, v);
                p = stop + 1;
                if (v != '\r' && v != 127) {
                    memcpy(out, bytes, k);
                    out += k;
                }
                continue;
            }
        }
        size_t k = 1;
        if (c >= 128) {
            const char *next = p;
            uint32_t u = gfx_utf8(&next, end);
            k = (size_t)(next - p);
            if (u == 0xfffd && k == 1)
                c = '?';
            else {
                memmove(out, p, k);
                out += k;
                p = next;
                continue;
            }
        }
        if (c == '\r') {
            c = '\n';
            k += p + 1 < end && p[1] == '\n';
        }
        if (c == '\t')
            c = ' ';
        if ((c >= ' ' || c == '\n') && c != 127)
            *out++ = (char)c;
        p += k;
    }
    return (size_t)(out - s);
}

/* The value of an attribute, decoded, and its length. -1 when it is not there. Unlike attr() this
 * tells an empty one, and one that does not fit: -2. */
static int form_attr(const char *s, const char *name, char *out, size_t cap)
{
    size_t want = strlen(name);
    while (*s) {
        s += strspn(s, " \t\r\n/");
        size_t n = strcspn(s, "= \t\r\n/");
        bool match = n == want && starts(s, name);
        s += n;
        const char *after = s + strspn(s, " \t\r\n");
        size_t size = 0;
        const char *from = s;
        if (*after == '=') {
            s = after + 1;
            s += strspn(s, " \t\r\n");
            char quote = *s == '\'' || *s == '"' ? *s++ : 0;
            from = s;
            if (quote)
                s = scan_byte(s, s + strlen(s), quote);
            else
                s += strcspn(s, " \t\r\n");
            size = (size_t)(s - from);
            s += quote && *s;
        }
        if (!match)
            continue;
        if (size >= cap)
            return -2;
        memcpy(out, from, size);
        size = form_clean(out, size);
        out[size] = 0;
        return (int)size;
    }
    return -1;
}

static bool form_has(const char *rest, const char *name)
{
    return attr(rest, name, (char[1]){0}, 1) != MISSING;
}

/* ---- Records ---- */

/* Start a record. Everything up to record_end() is one, or nothing when there is no room. */
static void record_begin(html_t *p, char kind, int marks)
{
    form_state_t *f = &p->form;
    f->begun = (uint16_t)(p->saved + 1);
    f->full = p->saved + RECORD_HEAD + 1 > LINK_SPACE || f->number == UINT16_MAX;
    if (!f->full) {
        record_head(p->links + p->saved, kind, marks, kind == FORM ? f->begun : f->link, f->number);
        p->saved += RECORD_HEAD;
        p->links[p->saved] = 0;
    }
}

static void record_add(html_t *p, const char *s, size_t n)
{
    form_state_t *f = &p->form;
    f->full = f->full || p->saved + n + 1 > LINK_SPACE;
    if (!f->full) {
        memcpy(p->links + p->saved, s, n);
        p->saved += n;
        p->links[p->saved] = 0;
    }
}

/* An attribute as a text of the record. False when it is not there. */
static bool record_attr(html_t *p, const char *rest, const char *name)
{
    if (p->form.full)
        return false;
    int n = form_attr(rest, name, p->links + p->saved, LINK_SPACE - p->saved);
    if (n == -2)
        p->form.full = true;
    p->saved += n > 0 ? n : 0;
    return n >= 0;
}

static void record_next(html_t *p)
{
    record_add(p, (char[]){US}, 1);
}

/* The link of the record, or 0. `most` is how long it may be. A control that the reader can select
 * is read again in one piece, so it is short. */
static uint16_t record_end(html_t *p, int most)
{
    form_state_t *f = &p->form;
    int at = f->begun - 1;
    if (f->full || p->saved - at > most) {
        p->saved = at;
        form_stop(p, FORM_LONG);
        return 0;
    }
    p->links[p->saved++] = 0;
    return f->begun;
}

/* ---- In the rows ---- */

/* A row of its own, or several when `text` belongs to no control and needs them. */
static void form_row(html_t *p, uint16_t link, const char *text, int style)
{
    settle(p);
    break_line(p);
    manner_t was = p->as;
    p->as = (manner_t){.link = link, .style = (uint8_t)style, .start = was.start};
    p->look = p->form.look;
    if (link)
        place(p, text, (int)strlen(text), 0);
    else
        phrase(p, text);
    break_line(p);
    p->as = was;
    p->as.start = false;
}

static void form_shown(html_t *p)
{
    p->form.seen = true;
    p->read += CONTROL_WORTH;
}

/* A mark and the number of a control, which is how its row finds what was typed. */
static char *form_mark(const html_t *p, uint16_t link, int mark, char *out)
{
    *out = (char)mark;
    put_number(out + 1, record_number(p->links + link - 1));
    return out + 1 + DIGITS;
}

/* A field as wide as the page. Its text is one line of what it holds. */
static void form_field(html_t *p, uint16_t link, int mark, part_t text)
{
    char row[sizeof p->line.text - 1];
    size_t room = sizeof row - 2 - DIGITS, n = text.n < room ? text.n : room;
    while (n < text.n && n && ((unsigned char)text.p[n] & 0xc0) == 0x80)
        n--;
    if (!link || p->form.muted)
        return;
    char *at = form_mark(p, link, mark, row);
    for (size_t i = 0; i < n; i++)
        at[i] = text.p[i] == '\n' ? ' ' : text.p[i];
    at[n] = 0;
    form_row(p, link, row, FIELD_TEXT);
    form_shown(p);
}

/* A box or a button among the words. */
static void form_inline(html_t *p, uint16_t link, const char *text)
{
    web_row_t *r = &p->line;
    int n = (int)strlen(text);
    if (!link)
        return;
    settle(p);
    word_end(p);
    p->look = p->form.look;
    os_font_t font = word_face(p);
    int spaces = !*r->text ? 0 : p->apart ? 2 : 1, used = p->css ? p->wide : line_width(p, 0);
    if (spaces && (r->spans == SPANS || strlen(r->text) + n + 3 >= sizeof r->text ||
                   used + spaces * width(" ", font) + text_width(font, text, n) > line_room(p))) {
        new_line(p);
        spaces = 0;
    }
    uint16_t around_it = p->as.link;
    p->as.link = link;
    place(p, text, n, spaces);
    p->as.link = around_it;
    p->gap = true;
    p->apart = p->near = false;
    form_shown(p);
}

static void form_note(html_t *p, const char *text)
{
    if (!p->form.muted)
        form_row(p, 0, text, NOTE_TEXT);
}

/* How a control looks, which starts with this tag, and whether anybody sees it. */
static void form_look(html_t *p)
{
    p->form.muted = muted(p);
    dip(p);
    p->form.look = p->look;
}

/* Sites hide a box to tick and paint their own beside the words. Without it nobody could tick it,
 * so only one that hides together with what is around it stays out of sight. */
static bool form_bare_box(const html_t *p)
{
    const css_t *c = p->css;
    return c && c->leaf && c->deep > 1 && !(c->box[c->deep - 2].value & (CSS_GONE | CSS_GHOST));
}

/* ---- Controls ---- */

static void form_start(html_t *p, const char *rest)
{
    form_state_t *f = &p->form;
    char value[ADDRESS], url[ADDRESS];
    bool post = says(rest, "method", "post");
    int n = form_attr(rest, "action", value, sizeof value), why = FORM_GOOD;
    if (n == -2 || f->cut)
        why = FORM_LONG;
    else if (n < 1 || *value == '#')
        strcpy(url, p->page->url);
    else if (!address(url, p->base, value))
        why = FORM_OTHER;
    if (says(rest, "method", "dialog") || (post && says(rest, "enctype", "text/plain")))
        why = FORM_OTHER;
    if (post && says(rest, "enctype", "multipart/form-data"))
        why = FORM_FILES;
    *f = (form_state_t){.number = f->number, .look = f->look, .muted = f->muted};
    record_begin(p, FORM, post ? POSTS : 0);
    if (!why)
        record_add(p, url, strlen(url));
    f->link = record_end(p, CONTROL_MOST);
    if (why)
        form_stop(p, why);
    if (why && why != FORM_LONG)
        form_note(p, why == FORM_FILES ? T(FORM_FILES) : T(NO_FORM));
}

/* `rest` has the attributes of the button, or is "" for one that the page forgot. */
static uint16_t form_button(html_t *p, const char *rest, bool image)
{
    form_state_t *f = &p->form;
    const char *form = p->links + f->link - 1;
    char value[ADDRESS], url[ADDRESS];
    int marks = form[1] & POSTS, n = form_attr(rest, "formaction", value, sizeof value);
    part_t action = record_text(form, 0);
    if (says(rest, "formmethod", "post"))
        marks = POSTS;
    else if (says(rest, "formmethod", "get"))
        marks = 0;
    if (n > 0 && address(url, p->base, value))
        action = (part_t){url, strlen(url)};
    else if (n > 0 || n == -2)
        form_stop(p, FORM_OTHER);
    record_begin(p, BUTTON, marks | (image ? IMAGE : 0));
    record_add(p, action.p, action.n);
    record_next(p);
    record_attr(p, rest, "name");
    record_next(p);
    record_attr(p, rest, "value");
    return record_end(p, CONTROL_MOST);
}

/* What stands on it comes from the page, or is the usual word. Other browsers press the first
 * button also when the page hides it, so that one waits for the end of the form. */
static void form_button_show(html_t *p, uint16_t link, const char *says_it)
{
    form_state_t *f = &p->form;
    char text[76];
    if (f->muted) {
        f->spare = f->spare ? f->spare : link;
        return;
    }
    p->look = f->look;
    text[0] = IS_BUTTON;
    copy_text(text + 1, sizeof text - 6, *says_it ? says_it : T(SEND));
    one_line(text + 1, word_face(p), BUTTON_WIDE);
    strcat(text, (char[]){IS_ROOM, 0});
    f->button = true;
    form_inline(p, link, text);
}

static void form_input(html_t *p, const char *rest)
{
    form_state_t *f = &p->form;
    char type[16], look[96];
    if (form_attr(rest, "type", type, sizeof type) < 1)
        strcpy(type, "text");
    for (char *t = type; *t; t++)
        *t = (char)lower(*t);
    int named = form_attr(rest, "name", look, sizeof look);
    bool push = !strcmp(type, "submit"), image = !strcmp(type, "image");
    if (form_has(rest, "disabled") || !strcmp(type, "reset") || !strcmp(type, "button"))
        return;
    if (f->cut || ++f->fields > FIELDS)
        form_stop(p, FORM_LONG);
    if (push || image) {
        if (form_attr(rest, push ? "value" : "alt", look, sizeof look) < 1)
            *look = 0;
        form_button_show(p, form_button(p, rest, image), look);
        return;
    }
    if (!strcmp(type, "file")) {
        if (!(p->links[f->link] >> 2 & 7))
            form_note(p, T(FORM_FILES));
        form_stop(p, FORM_FILES);
        return;
    }
    if (!named || named == -1)
        return; /* Only a script could use it. */
    bool radio = !strcmp(type, "radio"), box = radio || !strcmp(type, "checkbox");
    /* What people do not see goes as it is. The plain look knows only what the tag itself says. */
    bool trap = form_attr(rest, "style", look, sizeof look) > 0 &&
                (strstr(look, "display:none") || strstr(look, "display: none"));
    f->muted = f->muted && !(box && form_bare_box(p));
    bool silent = !strcmp(type, "hidden") || trap || form_has(rest, "hidden") || f->muted;
    bool fixed = !box && !silent && form_has(rest, "readonly");
    if (silent && box && !form_has(rest, "checked"))
        return;
    if (silent || fixed || box) {
        bool on = box && form_has(rest, "checked");
        record_begin(p, silent || fixed ? SILENT : radio ? RADIO : CHECK, on ? TICKED : 0);
        record_attr(p, rest, "name");
        record_next(p);
        if (!f->full && is_word(record_text(p->links + f->begun - 1, 0), "_charset_"))
            record_add(p, "UTF-8", 5);
        else if (!record_attr(p, rest, "value") && box)
            record_add(p, "on", 2);
        uint16_t link = record_end(p, silent || fixed ? RECORD_MOST - 1 : CONTROL_MOST);
        char *mine = p->links + link - 1;
        if (link && radio && on) /* The last one counts. */
            for (char *r = p->links + f->link - 1; r < mine; r += strlen(r) + 1)
                if (*r == RADIO && same_part(record_text(r, 0), record_text(mine, 0)))
                    r[1] &= ~TICKED;
        if (fixed && link) {
            part_t value = record_text(mine, 1);
            char text[96];
            copy_text(text, sizeof text, value.p);
            p->gap = true;
            phrase(p, text);
            word_end(p);
            p->gap = true;
        } else if (link && !silent) {
            char text[2 + DIGITS];
            int mark = radio ? on ? IS_CHOSEN : IS_RADIO : on ? IS_ON : IS_OFF;
            *form_mark(p, link, mark, text) = 0;
            form_inline(p, link, text);
        }
        return;
    }
    bool secret = !strcmp(type, "password");
    record_begin(p, secret ? SECRET : LINE, 0);
    record_attr(p, rest, "name");
    record_next(p);
    if (form_attr(rest, "placeholder", look, HINT) > 0 ||
        form_attr(rest, "aria-label", look, HINT) > 0 || form_attr(rest, "title", look, HINT) > 0)
        record_add(p, look, strlen(look));
    record_next(p);
    if (!secret)
        record_attr(p, rest, "value");
    uint16_t link = record_end(p, CONTROL_MOST);
    if (link) {
        const char *r = p->links + link - 1;
        part_t value = record_text(r, 2);
        form_field(p, link, value.n ? HAS_TEXT : HAS_HINT, value.n ? value : record_text(r, 1));
    }
}

/* ---- Controls with text inside ---- */

static void form_option_end(html_t *p)
{
    form_state_t *f = &p->form;
    if (f->catches != OPTION)
        return;
    f->catches = SELECT;
    record_end(p, CONTROL_MOST);
}

static void form_select_end(html_t *p)
{
    form_state_t *f = &p->form;
    form_option_end(p);
    if (f->catches != SELECT)
        return;
    f->catches = 0;
    if (!f->select)
        return;
    char *list = p->links + f->select - 1, *end = p->links + p->saved, *first = NULL,
         *chosen = NULL;
    bool many = list[1] & MANY;
    for (char *r = list; r < end; r += strlen(r) + 1) {
        if (*r != OPTION)
            continue;
        if (!first && !(r[1] & OFF))
            first = r;
        if (r[1] & TICKED) {
            if (chosen && !many)
                chosen[1] &= ~TICKED;
            chosen = r;
        }
    }
    if (!chosen && !many && first) {
        chosen = first;
        chosen[1] |= TICKED;
    }
    part_t label = chosen ? record_text(chosen, chosen[1] & NAMED ? 1 : 0) : (part_t){"", 0};
    form_field(p, f->select, HAS_LIST, label);
    f->select = 0;
}

static void form_button_end(html_t *p)
{
    if (p->form.catches != BUTTON)
        return;
    p->form.catches = 0;
    form_button_show(p, p->form.waits, *p->label ? p->label : p->found);
}

static void form_area_end(html_t *p)
{
    form_state_t *f = &p->form;
    if (f->catches != AREA)
        return;
    f->catches = 0;
    f->raw = false;
    if (!f->full) {
        /* A new line right after the tag does not count. */
        size_t from = f->text, n = form_clean(p->links + from, p->saved - from);
        if (n && p->links[from] == '\n')
            memmove(p->links + from, p->links + from + 1, --n);
        p->saved = (int)(from + n);
    }
    uint16_t link = record_end(p, f->muted ? RECORD_MOST - 1 : CONTROL_MOST);
    if (!link)
        return;
    const char *r = p->links + link - 1;
    part_t value = record_text(r, 2);
    form_field(p, link, value.n ? HAS_TEXT : HAS_HINT, value.n ? value : record_text(r, 1));
}

static void form_end(html_t *p)
{
    form_state_t *f = &p->form;
    form_button_end(p);
    form_select_end(p);
    form_area_end(p);
    if (!f->link)
        return;
    f->number += f->number < UINT16_MAX;
    form_look(p);
    f->muted = false;
    /* A field sends with Enter in other browsers, so a page may have no button. */
    if (f->seen && !f->button)
        form_button_show(p, f->spare ? f->spare : form_button(p, "", false), "");
    if (p->page->clipped)
        form_stop(p, FORM_LONG);
    record_begin(p, FORM_END, 0);
    record_end(p, CONTROL_MOST);
    f->link = 0;
}

/* Words inside a control do not belong to the page. */
static bool form_catches(html_t *p, const char *bytes, int n)
{
    form_state_t *f = &p->form;
    if (p->fitting || (f->catches == BUTTON && muted(p)))
        return true;
    bool space = (unsigned char)*bytes <= ' ';
    size_t used = f->catches == BUTTON ? strlen(p->label) : (size_t)p->saved - f->text;
    if (space)
        f->gap = used > 0;
    else if (f->catches == BUTTON) {
        if (used + n + 2 >= sizeof p->label) {
            /* The end of the button was left out, so the rest belongs to the page. */
            form_button_end(p);
            return false;
        }
        if (f->gap)
            p->label[used++] = ' ';
        memcpy(p->label + used, bytes, n);
        p->label[used + n] = 0;
        f->gap = false;
    } else if (f->catches == OPTION) {
        if (f->gap)
            record_add(p, " ", 1);
        record_add(p, bytes, n);
        f->gap = false;
    }
    return true;
}

/* A tag while the page is only looked through. What is written in a field or a list is no text of
 * the page, and a tag there is none. */
static void form_noted(html_t *p, int tag, bool close)
{
    form_state_t *f = &p->form;
    if (!form_knows(tag))
        return;
    if (tag == TAG_SELECT)
        f->catches = close ? 0 : SELECT;
    else if (tag != TAG_OPTION && tag != TAG_OPTGROUP)
        f->catches = 0;
    f->raw = tag == TAG_TEXTAREA && !close;
    f->match = 0;
}

static void form_list(html_t *p, const char *rest)
{
    form_state_t *f = &p->form;
    word_end(p);
    f->select = 0;
    if (++f->fields > FIELDS)
        form_stop(p, FORM_LONG);
    if (!form_has(rest, "disabled")) {
        record_begin(p, SELECT, form_has(rest, "multiple") ? MANY : 0);
        record_attr(p, rest, "name");
        f->select = record_end(p, 256);
    }
    f->catches = SELECT;
}

static void form_option(html_t *p, const char *rest)
{
    form_state_t *f = &p->form;
    int marks = (form_has(rest, "selected") ? TICKED : 0) | (form_has(rest, "disabled") ? OFF : 0);
    bool named = form_has(rest, "value");
    record_begin(p, OPTION, marks | (named ? NAMED : 0));
    if (named) {
        record_attr(p, rest, "value");
        record_next(p);
    }
    f->text = (uint16_t)p->saved;
    f->gap = false;
    f->catches = OPTION;
}

static void form_area(html_t *p, const char *rest)
{
    form_state_t *f = &p->form;
    char hint[HINT];
    word_end(p);
    if (++f->fields > FIELDS)
        form_stop(p, FORM_LONG);
    record_begin(p, AREA, 0);
    record_attr(p, rest, "name");
    record_next(p);
    if (form_attr(rest, "placeholder", hint, sizeof hint) > 0 ||
        form_attr(rest, "aria-label", hint, sizeof hint) > 0)
        record_add(p, hint, strlen(hint));
    record_next(p);
    f->text = (uint16_t)p->saved;
    f->catches = AREA;
}

/* A button whose words follow. */
static void form_press(html_t *p, const char *rest)
{
    form_state_t *f = &p->form;
    word_end(p);
    if (++f->fields > FIELDS)
        form_stop(p, FORM_LONG);
    f->waits = form_button(p, rest, false);
    if (form_attr(rest, "aria-label", p->found, 60) < 1 &&
        form_attr(rest, "title", p->found, 60) < 1)
        p->found[0] = 0;
    p->label[0] = 0;
    f->catches = BUTTON;
    f->gap = false;
}

/* The picture on a button may have the only words. */
static void form_sign(html_t *p, const char *rest)
{
    if (p->form.catches == BUTTON && !*p->found && form_attr(rest, "alt", p->found, 60) < 0)
        p->found[0] = 0;
}

/* True when the tag was part of a form and nothing else. */
static bool form_tag(html_t *p, int tag, const char *rest, bool close)
{
    form_state_t *f = &p->form;
    if (!form_knows(tag))
        return false;
    /* Each of them ends what was open, also when its end was left out. */
    bool was = f->catches,
         off = tag == TAG_BUTTON && (form_has(rest, "disabled") || says(rest, "type", "button") ||
                                     says(rest, "type", "reset"));
    form_button_end(p);
    form_option_end(p);
    if (tag != TAG_OPTION && tag != TAG_OPTGROUP)
        form_select_end(p);
    /* In any look of the page the same control gets the same number. */
    if (!close && f->number < UINT16_MAX)
        f->number++;
    if (f->cut && !close && tag != TAG_FORM)
        form_stop(p, FORM_LONG);
    if (tag == TAG_FORM) {
        if (close)
            form_end(p);
        else if (!f->link) {
            form_look(p);
            form_start(p, rest);
        }
        return false; /* It parts the words as well. */
    }
    if (tag == TAG_OPTION || tag == TAG_OPTGROUP) {
        if (f->catches != SELECT)
            return false;
        if (!close && tag == TAG_OPTION && f->select)
            form_option(p, rest);
        return true;
    }
    if (tag == TAG_TEXTAREA && !close) {
        f->raw = true;
        f->match = 0;
    }
    if (close || !f->link || off)
        return was && close;
    form_look(p);
    if (tag == TAG_INPUT)
        form_input(p, rest);
    else if (tag == TAG_SELECT)
        form_list(p, rest);
    else if (tag == TAG_TEXTAREA)
        form_area(p, rest);
    else
        form_press(p, rest);
    return true;
}

/* Bytes of a <textarea>. Outside of a form they are words of the page. */
static void form_raw_text(html_t *p, const char *s, size_t n)
{
    if (p->form.catches == AREA)
        record_add(p, s, n);
    else if (!p->survey && !p->fitting)
        while (n--)
            text_byte(p, *s++);
}

/* One byte of it. False when its end is there, and then the byte belongs to that tag. */
static bool form_raw(html_t *p, char c)
{
    static const char end[] = "</textarea";
    form_state_t *f = &p->form;
    if (f->match == sizeof end - 1) {
        f->match = 0;
        if (c == '>' || c == '/' || (unsigned char)c <= ' ') {
            form_area_end(p);
            f->raw = f->cut = false;
            p->inside = true;
            p->quote = 0;
            memcpy(p->tag, end + 1, sizeof end - 2);
            p->tag_size = sizeof end - 2;
            return false;
        }
        form_raw_text(p, end, sizeof end - 1);
    } else if (lower((unsigned char)c) == end[f->match]) {
        f->match++;
        return true;
    } else if (f->match) {
        form_raw_text(p, end, f->match);
        f->match = 0;
    }
    if (c == '<')
        f->match = 1;
    else
        form_raw_text(p, &c, 1);
    return true;
}

/* ---- Runs of bytes that mean nothing one by one ---- */

/* Pass the rest of a script, a comment, a long attribute or a <textarea> in steps of 16 bytes.
 * Returns how many bytes. */
static int html_skip(html_t *p, const char *data, int count)
{
    const char *end = data + count;
    if (p->form.raw) {
        if (p->form.match || (p->form.catches != AREA && !p->survey && !p->fitting))
            return 0;
        end = scan_byte(data, end, '<');
        form_raw_text(p, data, (size_t)(end - data));
    } else if (!p->inside) {
        if (!p->hidden || p->data || p->sheet)
            return 0;
        end = scan_byte(data, end, '<');
    } else if (p->comment) {
        end = scan_byte(data, end, '>');
        if (end - data > 1)
            memcpy(p->tag, end - 2, 2);
        else if (end > data) {
            p->tag[0] = p->tag[1];
            p->tag[1] = *data;
        }
    } else if (p->quote && p->worth != CHOOSE) {
        /* Up to a byte that tag_byte() has a question about. */
        int size = p->tag_size - p->value;
        if (p->worth == KEEP && size < 6)
            return 0;
        end = scan_byte(data, end, p->quote);
        int room = VALUE_MAX - size, n = (int)(end - data);
        room = room < TAG_MAX - 1 - p->tag_size ? room : TAG_MAX - 1 - p->tag_size;
        room = p->worth == DROP || room < 0 ? 0 : room;
        if (n > room) {
            p->cut = true;
            p->form.cut = p->form.cut || p->worth == WHOLE;
            n = room;
        }
        memcpy(p->tag + p->tag_size, data, (size_t)n);
        p->tag_size += n;
    } else
        return 0;
    return (int)(end - data);
}
#pragma GCC pop_options
