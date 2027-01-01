/* HTML that arrives in pieces cut anywhere becomes the rows of a page. */
#pragma once
#include "tags.h"

/* --- What a page says about itself --- */

static void meta_tag(html_t *p, const char *at)
{
    char name[24], value[ABOUT];
    if (attr(at, "property", name, sizeof name) != GIVEN &&
        attr(at, "name", name, sizeof name) != GIVEN)
        return;
    int given = attr(at, "content", value, sizeof value - 3);
    if (given < GIVEN)
        return;
    if (is(name, "description") || is(name, "og:description")) {
        if (given == LONG_VALUE)
            strcat(value, "…");
        if (strlen(value) > strlen(p->about))
            strcpy(p->about, value);
    } else if (is(name, "og:title") && !p->headline_done)
        copy_text(p->headline, sizeof p->headline, value);
    else if (is(name, "og:type"))
        p->is_article = is(value, "article");
    else if (is(name, "og:image") && given == GIVEN && !*p->cover && readable(value)) {
        if (!address(p->cover, p->base, value))
            *p->cover = 0;
    } else if (is(name, "og:image:width"))
        p->cover_w = (uint16_t)strtoul(value, NULL, 10);
    else if (is(name, "og:image:height"))
        p->cover_h = (uint16_t)strtoul(value, NULL, 10);
}

/* The smallest icon from 48 pixels on is the best: it gets smaller anyway. */
static void icon_tag(html_t *p, const char *at)
{
    char rel[40], type[16], size[8], value[ADDRESS];
    if (attr(at, "rel", rel, sizeof rel) != GIVEN || !strstr(rel, "icon") || strstr(rel, "mask"))
        return;
    bool apple = starts(rel, "apple");
    int given = attr(at, "type", type, sizeof type);
    if ((given && !is(type, "image/png")) || attr(at, "href", value, sizeof value) != GIVEN)
        return;
    bool png = ends(value, path_end(value), ".png");
    if (!readable(value) || (!png && !given && !apple))
        return;
    int wide = attr(at, "sizes", size, sizeof size) == GIVEN ? (int)strtoul(size, NULL, 10)
               : apple                                       ? 180
                                                             : 0;
    int price = !wide ? 900 : wide < 48 ? 1000 - wide : wide;
    char url[ADDRESS];
    if ((p->icon_cost && price >= p->icon_cost) || !address(url, p->base, value))
        return;
    p->icon_cost = price;
    strcpy(p->icon, url);
}

static void text_byte(html_t *p, char c);

static void literal_entity(html_t *p)
{
    p->entity[p->entity_size] = 0;
    p->entity_size = 0;
    phrase(p, p->entity);
}

/* Words that may have the marks of HTML. */
static void told(html_t *p, const char *s)
{
    while (*s)
        text_byte(p, *s++);
    if (p->entity_size)
        literal_entity(p);
}

/* The text of an article in the data for search engines. Its rows go where they come and stay out
 * of sight unless the page turns out to have nothing else. */
static void article_start(html_t *p)
{
    settle(p);
    end_block(p);
    p->before = p->as;
    p->as = (manner_t){.start = true};
    p->title = false;
    p->telling = true;
    p->markup_size = 0;
    p->article.from = (uint16_t)p->page->count;
}

static void article_end(html_t *p)
{
    if (p->entity_size)
        literal_entity(p);
    end_block(p);
    int rows = p->page->count - p->article.from;
    p->article.rows = (uint16_t)rows;
    p->between += rows;
    if (p->paragraph)
        p->paragraph += rows;
    p->as = p->before;
    p->as.start = true;
    p->telling = false;
}

static void article_character(html_t *p, uint32_t c)
{
    if (p->page->count - p->article.from >= ARTICLE_ROWS)
        return;
    bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    bool line = c == '\n';
    if (p->markup_size == 1 && !letter && c != '/') {
        p->markup_size = 0;
        text_byte(p, '<');
    }
    if (p->markup_size) {
        /* Some put the tags of their page here. Paragraphs are all that matters. */
        if (c != '>') {
            if (p->markup_size < (int)sizeof p->markup && c != '/')
                p->markup[p->markup_size++ - 1] = (char)lower((int)c);
            return;
        }
        const char *t = p->markup;
        int n = p->markup_size - 1;
        p->markup_size = 0;
        line = n && (*t == 'p' || *t == 'd' || *t == 'l' || *t == 'h' || *t == 'u' || *t == 'o' ||
                     *t == 't' || (*t == 'b' && n > 1 && (t[1] == 'r' || t[1] == 'l')));
        if (!line)
            return;
    }
    if (line) {
        if (p->entity_size)
            literal_entity(p);
        end_block(p);
    } else if (c == '<')
        p->markup_size = 1;
    else {
        char bytes[4];
        int n = encode_utf8(bytes, c);
        for (int i = 0; i < n; i++)
            text_byte(p, bytes[i]);
    }
}

static void article_event(void *context, const json_t *j, moment_t what, uint32_t c)
{
    html_t *p = context;
    if (!j->depth || j->depth > LEVELS || json_list(j) || what == OPENS || what == CLOSES)
        return;
    int name = j->at[j->depth];
    if (name == HEADLINE && !p->headline_done) {
        size_t n = strlen(p->headline);
        char bytes[4];
        int k = what == CHARACTER ? encode_utf8(bytes, c) : 0;
        if (what == BEGINS)
            p->headline[0] = 0;
        else if (what == ENDS)
            p->headline_done = *p->headline;
        else if (n + k < sizeof p->headline) {
            memcpy(p->headline + n, bytes, k);
            p->headline[n + k] = 0;
        }
    } else if (name == ARTICLE_BODY && (p->telling || !p->article.rows)) {
        if (what == BEGINS)
            article_start(p);
        else if (what == ENDS)
            article_end(p);
        else
            article_character(p, c);
    }
}

/* --- Tags --- */

/* Four groups need their order: what is inside the first is no text, the second end a line, the
 * third begins a block and the last makes controls of forms. */
enum { TAG_SCRIPT, TAG_STYLE, TAG_SVG, TAG_TEMPLATE, TAG_DATALIST, TAG_IFRAME, TAG_BR };
enum { TAG_DIV = TAG_BR + 1, TAG_TR, TAG_DT, TAG_DD, TAG_NAV, TAG_FORM, TAG_OPTION, TAG_P };
enum { TAG_UL = TAG_P + 1, TAG_OL, TAG_DL, TAG_TABLE, TAG_HR, TAG_MAIN, TAG_PRE, TAG_BLOCKQUOTE };
enum { TAG_SECTION = TAG_BLOCKQUOTE + 1, TAG_ASIDE, TAG_HEADER, TAG_FOOTER, TAG_ARTICLE };
enum { TAG_FIGURE = TAG_ARTICLE + 1, TAG_TITLE, TAG_BODY, TAG_NOSCRIPT, TAG_META, TAG_LINK };
enum { TAG_PICTURE = TAG_LINK + 1, TAG_SOURCE, TAG_IMG, TAG_BASE, TAG_A, TAG_LI, TAG_FIGCAPTION };
enum { TAG_TD = TAG_FIGCAPTION + 1, TAG_TH, TAG_BUTTON, TAG_INPUT, TAG_SELECT, TAG_TEXTAREA };
enum { TAG_OPTGROUP = TAG_TEXTAREA + 1, TAGS };

static int tag_number(const char *s, size_t n)
{
    static const char names[TAGS][11] = {
        "script", "style",      "svg",     "template", "datalist", "iframe",     "br",
        "div",    "tr",         "dt",      "dd",       "nav",      "form",       "option",
        "p",      "ul",         "ol",      "dl",       "table",    "hr",         "main",
        "pre",    "blockquote", "section", "aside",    "header",   "footer",     "article",
        "figure", "title",      "body",    "noscript", "meta",     "link",       "picture",
        "source", "img",        "base",    "a",        "li",       "figcaption", "td",
        "th",     "button",     "input",   "select",   "textarea", "optgroup"};
    int first = lower(*s);
    for (int i = TAGS; n && n < sizeof *names && i--;)
        if (*names[i] == first && !names[i][n] && names[i][n - 1] && starts(s, names[i]))
            return i;
    return TAGS;
}

#include "form_read.h"

/* Small for the cache, like css_open(). */
#pragma GCC push_options
#pragma GCC optimize("Os")

static void heading_tag(html_t *p, int level, bool close)
{
    if (level == 1)
        settle(p);
    end_block(p);
    int row = p->page->count;
    if (level == 1 && !close && !p->found_body) {
        p->heading = row;
        p->between = 0;
    } else if (level == 1 && close) {
        if (!p->headed)
            p->headed = row;
        if (!p->found_body) {
            p->heading_end = row;
            p->lead.rows = 0;
        }
    }
    p->as.style = close ? BODY_TEXT : level < 3 ? TITLE_TEXT : HEADING_TEXT;
    /* A heading holds on to its text. */
    p->as.start = !close;
}

/* Lists of languages and facts can come first even in the main part. The page opens at the first
 * paragraph of some length. A title that is far above comes along, with the first picture on the
 * way. */
static void paragraph_tag(html_t *p, bool close)
{
    int row = p->page->count;
    if (p->main && !p->found_body && row - p->paragraph > 1 && p->paragraph) {
        bool near = p->paragraph - p->heading - p->between < VISIBLE;
        p->found_body = true;
        p->lifted = !near && p->heading_end > p->heading && p->heading_end <= p->paragraph;
        p->page->body = near ? p->heading : p->paragraph;
    }
    p->paragraph = close ? 0 : row;
}

/* Before the link changes: the name of a picture is for one without words. */
static void link_ends(html_t *p)
{
    const web_row_t *r = &p->line;
    if (p->hold != AS_WORDS)
        return;
    word_end(p);
    if (p->weak && r->spans && r->span[r->spans - 1].link == p->as.link)
        p->hold = NOTHING;
    settle(p);
}

static void link_tag(html_t *p, const char *at, bool close)
{
    char value[ADDRESS], url[ADDRESS];
    link_ends(p);
    if (close)
        set_link(p, NULL);
    else if (attr(at, "href", value, sizeof value) == GIVEN && address(url, p->base, value))
        set_link(p, url);
}

static void caption_tag(html_t *p, bool close)
{
    end_line(p);
    if (!close && !p->caption) {
        p->outside = p->as;
        p->as.style = NOTE_TEXT;
    } else if (close && p->caption) {
        settle(p);
        p->as = p->outside;
        p->as.start = true;
    }
    p->caption = !close;
}

/* --- The look of a page, see css.h --- */

static bool sheet_counts(const char *at)
{
    char media[160];
    int given = attr(at, "media", media, sizeof media);
    return given < GIVEN || (given == GIVEN && css_media(media));
}

/* A style sheet that the page links to. */
static void sheet_link(html_t *p, const char *at)
{
    char rel[80], value[ADDRESS];
    if (p->sheets < SHEETS && attr(at, "rel", rel, sizeof rel) == GIVEN &&
        css_says(rel, "stylesheet") && !css_says(rel, "alternate") && sheet_counts(at) &&
        attr(at, "href", value, sizeof value) == GIVEN &&
        address(p->desk.sheet[p->sheets], p->base, value))
        p->sheets++;
}

/* Scripts that count visitors or show ads. Without a network they do nothing but take time. */
static bool idle_script(const char *url)
{
    static const char *const hosts[] = {"googletagmanager.com/",   "google-analytics.com/",
                                        "doubleclick.net/",        "googlesyndication.com/",
                                        "cloudflareinsights.com/", "facebook.net/",
                                        "cookielaw.org/",          "hotjar.com/"};
    for (size_t i = 0; i < sizeof hosts / sizeof *hosts; i++)
        if (strstr(url, hosts[i]))
            return true;
    return false;
}

/* A script with an address of its own. The machine runs no `nomodule`, so that one is not noted. */
static void script_link(html_t *p, const char *at)
{
    char value[ADDRESS];
    if (p->named < SCRIPTS && !attr(at, "nomodule", value, sizeof value) &&
        attr(at, "src", value, sizeof value) == GIVEN &&
        address(p->desk.script[p->named], p->base, value) && !idle_script(p->desk.script[p->named]))
        p->named++;
}

/* A tag while the page is only looked through. */
static void noted_tag(html_t *p, int tag, const char *name, const char *at, bool close)
{
    if (tag == TAG_TITLE)
        p->title = !close;
    else if (tag == TAG_BODY)
        p->title = false;
    /* A page whose rules found no room is fitted again later. */
    bool fits = p->fitting && !(p->survey && p->css->crowded);
    if (fits && close)
        css_close(p->css, name);
    else if (fits)
        css_open(p->css, name, at);
    if (p->survey && !close) {
        p->dressed = css_survey(p->desk.map, name, at) || p->dressed;
        if (tag == TAG_LINK)
            sheet_link(p, at);
    }
}

/* What the style of the page makes of a tag. True when nothing is left to do for it. */
static bool styled_tag(html_t *p, int tag, const char *name, const char *at, bool close)
{
    css_t *c = p->css;
    if (tag == TAG_A)
        link_ends(p);
    word_end(p);
    if (close)
        css_close(c, name);
    else
        css_open(c, name, at);
    const css_box_t *b = &c->tagged;
    if (c->mute) {
        /* What it says about the page counts, but it has no place on it. */
        if (tag == TAG_A && close)
            p->as.link = 0;
        if (tag != TAG_IMG)
            return tag < TAG_TITLE || tag > TAG_BASE;
        p->best = 0;
        p->unreadable = p->sources = false;
        return true;
    }
    bool in_line = b->is & (CSS_IN_LINE | CSS_FLOWS);
    if (b->is & CSS_STANDS)
        end_line(p);
    else if (b->is & CSS_IN_LINE && b->value & CSS_APART)
        p->near = true;
    if (!in_line && b->value & (close ? CSS_BELOW : CSS_ABOVE))
        p->ruled = true;
    if (!in_line && b->value & CSS_ROOMY && !(b->group & (CSS_TABLE | CSS_ROW | CSS_CELL)) &&
        !(close && b->value & CSS_LEFT))
        p->roomy = true;
    if (b->group == CSS_ROW) {
        /* An empty row of a table is there for the room it takes. */
        if (close && p->placed == p->row_at && !p->line.text[0])
            p->as.start = true;
        p->row_at = p->placed;
    }
    if (b->is & CSS_FLOWS) {
        p->gap = true;
        if (b->group == CSS_ITEM) {
            p->apart = true;
            p->as.item = p->as.bullet = false;
        }
        return true;
    }
    if (b->value & CSS_LEFT && tag != TAG_IMG) {
        /* A number of votes, or an arrow, stands beside what comes next. */
        if (!close && !in_line)
            end_line(p);
        if (!close && !p->glue)
            p->float_from = p->line.text[0] ? -1 : p->page->count;
        if (close && p->line.text[0] && !p->framing && p->float_from == p->page->count &&
            p->wide <= FLOAT_WIDE)
            p->glue = true;
    }
    if (b->group == CSS_ITEM && b->value & CSS_BARE) {
        end_line(p);
        p->as.item = p->as.bullet = false;
        return true;
    }
    return false;
}

static void tag_end(html_t *p)
{
    p->tag[p->tag_size] = 0;
    const char *at = p->tag;
    bool close = *at == '/';
    at += close;
    size_t n = 0;
    while (at[n] && at[n] != '/' && !white(at[n]))
        n++;
    int tag = tag_number(at, n);
    bool level = n == 2 && lower(*at) == 'h' && at[1] >= '1' && at[1] <= '6';
    if (p->hidden) {
        if (close && tag + 1 == p->hidden) {
            p->hidden = 0;
            p->data = false;
            if (p->sheet)
                css_sheet(p->css);
            p->sheet = false;
            if (p->telling)
                article_end(p);
        }
        return;
    }
    if (p->same)
        settle(p);
    if ((p->survey || p->css) && tag > TAG_IFRAME) {
        char name[12] = "";
        if (!n || n >= sizeof name)
            return;
        for (size_t i = 0; i < n; i++)
            name[i] = (char)lower(at[i]);
        if (tag == TAG_NAV)
            p->nav = !close;
        if (p->survey || p->fitting) {
            noted_tag(p, tag, name, at + n, close);
            form_noted(p, tag, close);
            if (tag != TAG_BASE)
                return;
        } else if (form_around(p, tag)) {
            /* What is inside a control has a style and no place on the page. */
            if (close)
                css_close(p->css, name);
            else
                css_open(p->css, name, at + n);
        } else {
            /* A button ends while it still has its style, a list after it. */
            bool first = close && tag != TAG_SELECT;
            bool done = first && form_tag(p, tag, at + n, close);
            done = styled_tag(p, tag, name, at + n, close) || done;
            if ((!first && form_tag(p, tag, at + n, close)) || done)
                return;
        }
    } else if (tag > TAG_IFRAME && !form_around(p, tag) && form_tag(p, tag, at + n, close))
        return;
    if (tag > TAG_IFRAME && form_around(p, tag)) {
        if (tag == TAG_IMG)
            form_sign(p, at + n);
        return;
    }
    if (level) {
        heading_tag(p, at[1] - '0', close);
        return;
    }
    at += n;
    if (tag <= TAG_IFRAME) {
        if (close || p->tag[p->tag_size - 1] == '/')
            return;
        p->hidden = (uint8_t)(tag + 1);
        if (tag == TAG_STYLE) {
            p->dressed = true;
            p->sheet = p->fitting && sheet_counts(at);
        } else if (tag == TAG_SCRIPT && p->survey)
            script_link(p, at);
        else if (tag == TAG_SCRIPT && !p->fitting) {
            p->scripted = true;
            p->data = says(at, "type", "application/ld+json");
            json_start(&p->json, article_event, p);
        }
    } else if (tag <= TAG_OPTION) {
        /* An empty box in a table does not part a number from its title. */
        if (p->cell && !p->letters && tag == TAG_DIV)
            return;
        end_line(p);
        if (tag == TAG_NAV)
            p->nav = !close;
    } else if (tag <= TAG_FIGURE) {
        if (tag == TAG_FIGURE && close && p->caption)
            caption_tag(p, true);
        /* The place of these on the page counts, so a picture in front of them gets its rows. */
        if (tag == TAG_P || tag == TAG_PRE || tag == TAG_MAIN)
            settle(p);
        end_block(p);
        if (tag == TAG_UL || tag == TAG_OL || tag == TAG_DL)
            p->as.item = p->as.bullet = false;
        else if (tag == TAG_PRE)
            p->pre = !close;
        else if (tag == TAG_P)
            paragraph_tag(p, close);
        else if (tag == TAG_MAIN && !close && !p->main) {
            p->main = true;
            p->page->body = p->heading = p->main_from = p->page->count;
            p->between = p->heading_end = 0;
        }
    } else
        switch (tag) {
        case TAG_TITLE:
            p->title = !close;
            break;
        case TAG_BODY:
            p->title = false;
            break;
        case TAG_NOSCRIPT:
            p->noscript = !close;
            break;
        case TAG_META:
            meta_tag(p, at);
            break;
        case TAG_LINK:
            icon_tag(p, at);
            break;
        case TAG_PICTURE:
            p->sources = !close;
            p->best = 0;
            p->unreadable = false;
            break;
        case TAG_SOURCE:
            source_tag(p, at);
            break;
        case TAG_IMG:
            picture_tag(p, at);
            break;
        case TAG_BASE: {
            char value[ADDRESS], url[ADDRESS];
            if (attr(at, "href", value, sizeof value) == GIVEN && address(url, p->base, value))
                strcpy(p->base, url);
            break;
        }
        case TAG_A:
            link_tag(p, at, close);
            break;
        case TAG_LI:
            end_line(p);
            p->as.item = p->as.bullet = !close;
            break;
        case TAG_FIGCAPTION:
            caption_tag(p, close);
            break;
        case TAG_TD:
        case TAG_TH:
        case TAG_BUTTON:
            /* Cells and choices stand apart even without a space in the source. */
            word_end(p);
            p->gap = true;
            p->cell = tag != TAG_BUTTON;
            break;
        default:
            break;
        }
}

#pragma GCC pop_options

static bool among(const char *name, const char *const *list, size_t n)
{
    int first = lower(*name);
    for (size_t i = 0; i < n; i++)
        if (*list[i] == first && is(name, list[i]))
            return true;
    return false;
}

/* The name in front of the value that begins says whether to keep it. Some sites put more into the
 * tag of a picture than the whole page has text. */
static void value_start(html_t *p)
{
    static const char *const kept[] = {
        "href",          "src",           "alt",       "width",       "height", "content",
        "name",          "property",      "rel",       "type",        "sizes",  "data-src",
        "data-lazy-src", "data-original", "data-lazy", "aria-hidden", "role"};
    static const char *const sends[] = {"name", "value", "action", "formaction"};
    static const char *const shows[] = {"method", "enctype", "formmethod", "placeholder",
                                        "title",  "style",   "aria-label"};
    static const char *const dress[] = {"class", "id",    "style", "bgcolor", "color",
                                        "align", "media", "text",  "link"};
    static const char *const lists[] = {"srcset", "data-srcset", "data-lazy-srcset"};
    int end = p->tag_size;
    while (end && white(p->tag[end - 1]))
        end--;
    if (end && p->tag[end - 1] == '=')
        end--;
    while (end && white(p->tag[end - 1]))
        end--;
    int from = end;
    for (char c; from && !white(c = p->tag[from - 1]) && c != '/' && c != '"' && c != '\'';)
        from--;
    char name[20] = "";
    if (end - from < (int)sizeof name)
        memcpy(name, p->tag + from, (size_t)(end - from));
    bool control = form_begins(p);
    p->worth = control && among(name, sends, sizeof sends / sizeof *sends)                 ? WHOLE
               : control && among(name, shows, sizeof shows / sizeof *shows)               ? KEEP
               : (p->survey || p->css) && among(name, dress, sizeof dress / sizeof *dress) ? KEEP
               : among(name, kept, sizeof kept / sizeof *kept)                             ? KEEP
               : among(name, lists, sizeof lists / sizeof *lists)                          ? CHOOSE
                                                                                           : DROP;
    if (p->tag_size >= TAG_MAX - 1) {
        p->worth = DROP;
        p->form.cut = true;
    }
    p->value = p->kept = p->tag_size + 1;
    p->cheapest = 0;
    p->cut = false;
}

/* One address of a list is complete. Only the best of them stays. */
static void choice_end(html_t *p)
{
    char *s = p->tag + p->kept;
    p->tag[p->tag_size] = 0;
    size_t n = strlen(s), skip = strspn(s, BLANK ",");
    while (n > skip && strchr(BLANK ",", s[n - 1]))
        s[--n] = 0;
    int c = n > skip && !p->cut && !starts(s + skip, "data:") ? cost(s + skip) : 0;
    if (c && (!p->cheapest || c < p->cheapest)) {
        p->cheapest = c;
        memmove(p->tag + p->value, s + skip, n - skip);
        p->kept = p->value + (int)(n - skip);
    }
    p->tag_size = p->kept;
    p->cut = false;
}

static void tag_byte(html_t *p, char c)
{
    if (p->quote && c != p->quote) {
        int size = p->tag_size - (p->worth == CHOOSE ? p->kept : p->value);
        if (p->worth == KEEP && size == 5 && starts(p->tag + p->value, "data:"))
            p->worth = DROP;
        if (p->worth == CHOOSE && (c == ',' || strchr(BLANK, c)) && size) {
            /* An address may have commas inside. One at its end or after its width parts two. */
            const char *s = p->tag + p->kept;
            p->tag[p->tag_size] = 0;
            while (white(*s) || *s == ',')
                s++;
            bool blank = s[first_blank(s)];
            if (c == ',' ? blank : *s && !blank && s[strlen(s) - 1] == ',') {
                choice_end(p);
                return;
            }
        }
        if (p->worth == DROP || size >= VALUE_MAX) {
            p->cut = true;
            p->form.cut = p->form.cut || p->worth == WHOLE;
            return;
        }
    } else if (p->quote) {
        if (p->worth == CHOOSE)
            choice_end(p);
        p->quote = 0;
    } else if ((c == '\'' || c == '"') && !p->hidden) {
        value_start(p);
        p->quote = c;
    }
    if (p->tag_size < TAG_MAX - 1)
        p->tag[p->tag_size++] = c;
    else
        p->cut = p->form.cut = true;
}

static void text_byte(html_t *p, char byte)
{
    unsigned char c = (unsigned char)byte;
    if (p->used) {
        if ((c & 192) == 128) {
            p->partial[p->used++] = byte;
            if (p->used == p->need) {
                if (valid_utf8(p->partial, p->used))
                    character(p, p->partial, p->used);
                p->used = 0;
            }
            return;
        }
        p->used = 0;
    }
    if (p->entity_size) {
        if (c == ';') {
            p->entity[p->entity_size] = 0;
            unsigned v = entity(p->entity + 1);
            if (v) {
                char encoded[4];
                p->entity_size = 0;
                character(p, encoded, encode_utf8(encoded, v));
                return;
            }
        } else if (c > 32 && c < 127 && c != '<' && c != '&' &&
                   p->entity_size < (int)sizeof p->entity - 1) {
            p->entity[p->entity_size++] = byte;
            return;
        }
        literal_entity(p);
    }
    if (c == '&' && !p->plain)
        p->entity[p->entity_size++] = '&';
    else if (c < 128)
        character(p, &byte, 1);
    else if (c >= 194 && c <= 244) {
        p->partial[p->used++] = byte;
        p->need = c < 224 ? 2 : c < 240 ? 3 : 4;
    }
}

/* The same as tag_byte for the bytes up to the end of the tag, or to one that needs more care. */
static int tag_run(html_t *p, const char *s, int n)
{
    char *tag = p->tag;
    int k = 0, size = p->tag_size;
    while (k < n && size < TAG_MAX - 1) {
        if (!p->quote) {
            for (char c; k < n && size < TAG_MAX - 1; k++) {
                if ((c = s[k]) == '>' || c == '"' || c == '\'')
                    break;
                tag[size++] = c;
            }
            if (k == n || size == TAG_MAX - 1 || s[k] == '>')
                break;
            p->tag_size = size;
            value_start(p);
            p->quote = s[k];
        } else if (s[k] != p->quote) {
            if (p->worth == DROP) {
                p->cut = true;
                k = (int)(scan_byte(s + k, s + n, p->quote) - s);
                continue;
            }
            bool list = p->worth == CHOOSE, kept = p->worth == KEEP;
            int from = list ? p->kept : p->value, most = from + VALUE_MAX, start = k;
            if (size >= most || (kept && size - from == 5 && starts(tag + from, "data:")))
                break;
            /* The first five bytes say whether it is an address or a whole picture. */
            if (kept && size - from < 5)
                most = from + 5;
            if (most > TAG_MAX - 1)
                most = TAG_MAX - 1;
            for (char quote = p->quote, c; k < n && size < most && (c = s[k]) != quote; k++) {
                if (list && (c == ',' || white(c)))
                    break;
                tag[size++] = c;
            }
            if (k == start)
                break;
            continue;
        } else if (p->worth == CHOOSE)
            break;
        else
            p->quote = 0;
        tag[size++] = s[k++];
    }
    p->tag_size = size;
    return k;
}

/* Most bytes of a page mean the same as the one before them: a value that nobody needs, a script,
 * the letters of a word. Takes those at once and gives their number, or 0 when the next byte has to
 * go the long way through html_feed. */
static int html_run(html_t *p, const char *s, int n)
{
    int k = 0;
    if (p->data || p->comment || p->form.raw)
        return 0;
    if (p->inside)
        /* The first bytes can begin a comment. */
        return p->hidden || !p->tag_size || (p->tag_size < 3 && *p->tag == '!') ? 0
                                                                                : tag_run(p, s, n);
    /* What is inside a control of a form has its own way in the rows, and counts for nothing before
     * them. */
    bool control = p->form.catches;
    bool deaf = p->fitting ? control : p->survey || (!control && !p->title && muted(p));
    if (p->hidden ? p->sheet : deaf) {
        n = (int)(scan_byte(s, s + n, '<') - s);
        if (p->hidden)
            css_feed(p->css, s, n);
        else
            p->used = p->entity_size = 0;
        return n;
    }
    if (p->hidden || control || p->used || p->entity_size || p->plain || p->title)
        return 0;
    if (p->fitting) {
        uint32_t letters = 0;
        for (unsigned char c; k < n && (c = (unsigned char)s[k]) < 128 && c != '<' && c != '&'; k++)
            letters += c > ' ';
        *(p->css->mute ? &p->css->hidden : &p->shown) += letters;
        return k;
    }
    if (p->hold || p->framing)
        return 0;
    char *to = p->word + p->letters;
    int room = (int)sizeof p->word - 1 - p->letters;
    for (unsigned char c; k < n && k < room; k++) {
        if ((c = (unsigned char)s[k]) <= ' ' || c > 127 || c == '<' || c == '&')
            break;
        to[k] = (char)c;
    }
    if (!k)
        return 0;
    if (!p->letters)
        p->word_at = p->position;
    p->letters += k;
    p->word[p->letters] = 0;
    if (!p->nav && !p->noscript)
        p->read += (unsigned)k;
    return k;
}

static void html_feed(html_t *p, const char *data, int count)
{
    for (int i = 0; i < count && !p->error && p->page->count < MAX_ROWS; i++, p->position++) {
        int run = html_run(p, data + i, count - i);
        if (!run && (p->hidden || p->quote || p->comment || p->form.raw))
            run = html_skip(p, data + i, count - i);
        if (run) {
            i += run - 1;
            p->position += (uint32_t)run - 1;
            continue;
        }
        unsigned char c = (unsigned char)data[i];
        if (p->form.raw && form_raw(p, (char)c))
            continue;
        if (p->sheet && p->inside && !p->tag_size && c != '/')
            p->inside = false; /* Old pages put a sheet in an HTML comment. */
        if (p->data)
            json_feed(&p->json, data + i, 1);
        if (p->inside && !p->tag_size && !p->hidden && c != '/' && c != '!' && c != '?' &&
            !(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z')) {
            p->inside = false;
            character(p, "<", 1);
        }
        if (p->inside) {
            if (p->comment) {
                if (c == '>' && p->tag[0] == '-' && p->tag[1] == '-')
                    p->comment = p->inside = false;
                p->tag[0] = p->tag[1];
                p->tag[1] = (char)c;
                continue;
            }
            if (!p->quote && c == '>') {
                tag_end(p);
                if (p->css) {
                    css_settle(p->css);
                    p->pre = css_top(p->css)->value & CSS_PRE;
                }
                p->inside = false;
                continue;
            }
            if (c == '<' && p->hidden) {
                p->tag_size = 0;
                continue;
            }
            tag_byte(p, (char)c);
            if (p->tag_size == 3 && !memcmp(p->tag, "!--", 3) && !p->hidden)
                p->comment = true;
            continue;
        }
        if (c == '<' && !p->plain) {
            if (p->entity_size)
                literal_entity(p);
            p->used = 0;
            p->inside = true;
            p->tag_size = 0;
            p->form.cut = false;
        } else if (!p->hidden)
            text_byte(p, (char)c);
        else if (p->sheet)
            css_feed(p->css, data + i, 1);
    }
    if (p->page->count == MAX_ROWS)
        p->page->clipped = true;
}

static void search_event(void *context, const json_t *j, moment_t what, uint32_t c)
{
    html_t *p = context;
    if (what == OPENS && j->depth == 1)
        p->list = json_list(j);
    if (!p->list || j->depth < 2)
        return;
    if (j->depth == 2 && what == OPENS) {
        p->found[0] = p->label[0] = 0;
        p->too_long = false;
    } else if (j->depth == 2 && what == CLOSES && !p->too_long) {
        char url[ADDRESS];
        if (*p->found && address(url, NULL, p->found)) {
            p->as.style = HEADING_TEXT;
            set_link(p, url);
            phrase(p, *p->label ? p->label : site(url));
            set_link(p, NULL);
            end_line(p);
            p->as.style = NOTE_TEXT;
            url[8 + strcspn(url + 8, "/?")] = 0;
            phrase(p, site(url));
            end_block(p);
        }
    } else if (what == CHARACTER) {
        bool url = j->depth == 2 && j->at[2] == URL;
        if (!url && !(j->depth == 4 && j->at[2] == TITLE && j->at[4] == VALUE))
            return;
        char *s = url ? p->found : p->label;
        size_t n = strlen(s), cap = url ? sizeof p->found : sizeof p->label;
        char bytes[4];
        int k = encode_utf8(bytes, c);
        if (n + k < cap) {
            memcpy(s + n, bytes, k);
            s[n + k] = 0;
        } else if (url)
            p->too_long = true;
    }
}

/* Before the first byte. The rows go to the file from `page->rows` on. */
static void html_start(html_t *p, web_page_t *page)
{
    memset(p, 0, offsetof(html_t, links));
    p->page = page;
    strcpy(p->base, page->url);
    memset(page->part, 0, sizeof page->part);
    page->count = page->body = page->icon = page->pictures = 0;
    page->title[0] = 0;
    page->clipped = page->cut;
}

static void add_part(web_page_t *page, int from, int to)
{
    for (int i = 0; i < PARTS && from < to; i++)
        if (!page->part[i].rows) {
            page->part[i] = (web_part_t){(uint16_t)from, (uint16_t)(to - from)};
            page->count += to - from;
            return;
        }
}

/* Rows that follow on the page, without an article that stays out of sight among them. */
static void show_part(html_t *p, int from, int to)
{
    int hidden = p->article.from, after = hidden + p->article.rows;
    if (after > hidden && from <= hidden && to >= after) {
        add_part(p->page, from, hidden);
        from = after;
    }
    add_part(p->page, from, to);
}

/* Where a row of the file is on the page. */
static int shown_row(const web_page_t *page, int row)
{
    int at = 0;
    for (int i = 0; i < PARTS; i++) {
        const web_part_t *part = &page->part[i];
        if (row >= part->from && row < part->from + part->rows)
            return at + row - part->from;
        at += part->rows;
    }
    return 0;
}

static void cover_picture(html_t *p)
{
    uint16_t at =
        *p->cover && p->page->pictures < PICTURES ? keep_address(p, p->cover, ADDRESS_SPACE) : 0;
    if (!at)
        return;
    bool known =
        p->cover_w >= SMALLEST && p->cover_h >= SMALLEST && p->cover_w < 9999 && p->cover_h < 9999;
    open_picture(p, at, at, known ? p->cover_w : 0, known ? p->cover_h : 0);
    end_picture(p);
}

/* What ends the work on a page. BUILT: its scripts make it, so its own style is of no use. */
typedef enum { HTML_FAILED, HTML_DONE, HTML_BUILT } finish_t;

static finish_t html_finish(html_t *p)
{
    web_page_t *page = p->page;
    if (page->search && (!p->list || !json_whole(&p->json)))
        return HTML_FAILED;
    if (p->entity_size)
        literal_entity(p);
    if (p->telling)
        article_end(p);
    form_end(p);
    p->caption = false;
    settle(p);
    break_line(p);
    p->closing = true;
    p->as = (manner_t){.style = NOTE_TEXT, .start = true};
    if (page->clipped) {
        phrase(p, T(CLIPPED));
        end_line(p);
    }
    int rest = page->count;
    bool more = p->article.rows || *p->about || *p->headline;
    page->scripted = p->scripted;
    page->letters = (uint8_t)(p->read < 255 ? p->read : 255);
    page->frame = p->read < (more ? BARE : EMPTY_FRAME) && !p->article.rows;
    if (p->scripted && p->read < (more ? BARE : EMPTY_FRAME)) {
        if (p->css)
            return HTML_BUILT;
        /* The page is built by its scripts. What it says about itself has to do. */
        p->as = (manner_t){.style = TITLE_TEXT, .start = true};
        told(p, *p->headline ? p->headline : page->title);
        end_line(p);
        p->as = (manner_t){.style = NOTE_TEXT};
        phrase(p, T(SCRIPTS));
        end_block(p);
        cover_picture(p);
        p->as = (manner_t){.start = true};
        if (!p->article.rows)
            told(p, p->about);
        end_line(p);
        int all = page->count;
        page->count = page->body = 0;
        show_part(p, rest, all);
        add_part(page, p->article.from, p->article.from + p->article.rows);
        show_part(p, 0, rest);
        drain(p);
    } else {
        /* An article without a picture of its own gets the one it has for links to it. */
        if (rest - page->body < page->body / 8) {
            /* A front page, with its first paragraph at the very end. */
            page->body = p->main_from;
            p->lifted = false;
        }
        int body = page->body, from = p->lead.from, to = from + p->lead.rows;
        bool cover = p->is_article && !page->pictures && p->headed;
        if (cover)
            cover_picture(p);
        int all = page->count;
        page->count = 0;
        if (!p->lead.rows || to > body)
            from = to = body;
        if (p->lifted) {
            show_part(p, 0, p->heading);
            show_part(p, p->heading_end, from);
            show_part(p, to, body);
            page->body = page->count;
            show_part(p, p->heading, p->heading_end);
            show_part(p, from, to);
            show_part(p, rest, all);
            show_part(p, body, rest);
        } else {
            int cut = cover ? p->headed : rest;
            show_part(p, 0, cut);
            show_part(p, rest, all);
            show_part(p, cut, rest);
            page->body = body < rest ? shown_row(page, body) : 0;
        }
        drain(p);
    }
    for (int i = 0; i < page->pictures; i++)
        p->table[i].row = (uint16_t)shown_row(page, p->table[i].row);
    if (*p->icon)
        page->icon = keep_address(p, p->icon, ADDRESS_SPACE);
    /* Behind the rows come the looks of its words, the addresses and the pictures. */
    uint32_t at = page->rows + (uint32_t)p->written * sizeof(web_row_t);
    page->worn = p->css;
    page->links = at + (p->css ? sizeof p->css->looks : 0);
    page->table = page->links + (uint32_t)p->saved;
    page->end = page->table + page->pictures * (uint32_t)sizeof *p->table;
    bool fine =
        !p->error && os_seek(page->file, at) &&
        (!p->css || os_write(page->file, p->css->looks, sizeof p->css->looks)) &&
        (!p->saved || os_write(page->file, p->links, p->saved)) &&
        (!page->pictures || os_write(page->file, p->table, page->pictures * sizeof *p->table));
    return fine ? HTML_DONE : HTML_FAILED;
}
