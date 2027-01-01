/* What goes with each request, and the keys for forms and cookies. Included by app.c, which calls
 * these from its own steps: form_request() and form_read() around a request for a page,
 * part_stream() for a picture or a sheet, form_moved() on a redirect, form_rows() for the rows on
 * the screen, form_enter() and form_key() for the keys. The screens are in form_draw.h.
 *
 * All of it works in `work.form`, so what goes on behind the page stops first. */
#pragma once
/* Small rather than fast: this runs for a tag or a key. The loops over every byte are in scan.c. */
#pragma GCC push_options
#pragma GCC optimize("Os")

static void stop_job(browser_t *b);
static void alert(browser_t *b, const char *text);
static void show_rows(browser_t *b);
static void restore(browser_t *b);
static void request_page(browser_t *b);
static void next_link(browser_t *b, int delta);
static bool moved(const os_http_meta_t *meta);

/* The page with the form that is sent. One that is loaded again lies over it. */
static bool form_page(const browser_t *b, web_page_t *out)
{
    if (b->depth < 1 + b->reload)
        return false;
    if (b->reload)
        return page_behind(b, b->depth - 2, out);
    *out = b->now;
    return true;
}

static const char *form_why(int why)
{
    return why == FORM_FILES    ? T(FORM_FILES)
           : why == FORM_LONG   ? T(FORM_LONG)
           : why == FORM_SECRET ? T(FORM_SECRET)
           : why == FORM_LOST   ? T(FORM_LOST)
                                : T(NO_FORM);
}

static void form_alert(browser_t *b, const char *text)
{
    b->mode = READ_VIEW; /* The bar shows the page that has the form. */
    alert(b, text);
}

/* ---- Requests ---- */

static bool form_record_at(const web_page_t *page, uint16_t link, char out[ADDRESS])
{
    return link && os_seek(page->file, page->links + link - 1) &&
           memchr(out, 0, os_read(page->file, out, ADDRESS)) && is_record(out);
}

/* What the form sends, behind what `w` has already. */
static int form_body(browser_t *b, const web_page_t *page, uint16_t button, bool post, bool again,
                     form_writer_t *w)
{
    char record[ADDRESS];
    records_t r;
    if (!form_record_at(page, button, record) || page->serial != b->typed.page ||
        !records_from(&r, page->file, page->links, record_form(record), b->work.form.window))
        return FORM_LOST;
    return form_write(&r, &b->typed, record_form(record), button, post, again, w);
}

static void write_cookies(browser_t *b, form_writer_t *w, const char *url, bool post)
{
    static const char name[] = "Cookie: ";
    size_t n = jar_line(&b->jar, w->at + sizeof name - 1, COOKIE_LINE, url, b->foreign, post);
    if (!n)
        return;
    memcpy(w->at, name, sizeof name - 1);
    w->at += sizeof name - 1 + n;
    write_raw(w, "\r\n", 2);
}

static form_writer_t form_writer(browser_t *b)
{
    return (form_writer_t){.at = b->work.form.out,
                           .limit = b->work.form.out + sizeof b->work.form.out};
}

/* The system has its own copy now. */
static void form_wipe(browser_t *b)
{
    erase(b->work.form.out, sizeof b->work.form.out);
}

/* Add the cookies of the site, and the form when the page comes from one. */
static bool form_request(browser_t *b, os_http_t *req)
{
    static const char type[] = "Content-Type: application/x-www-form-urlencoded\r\n";
    const web_page_t *p = &b->loading;
    web_page_t from = {0};
    form_writer_t w = form_writer(b);
    bool known = p->sent_by && form_page(b, &from);
    write_cookies(b, &w, p->url, p->sent_by);
    if (known) {
        write_raw(&w, type, sizeof type - 1);
        /* Many sites take a form only with this line. After a redirect to another host it would
         * name a site that did not send the form there, so it is left out. */
        if (!b->hops || same_part(host_of(from.url), host_of(p->url))) {
            write_raw(&w, "Origin: ", 8);
            write_raw(&w, from.url, 8 + strcspn(from.url + 8, "/?#"));
            write_raw(&w, "\r\n", 2);
        }
    }
    write_raw(&w, "", 1);
    req->headers = b->work.form.out;
    req->flags |= OS_HTTP_COOKIES;
    b->cookies_due = true;
    if (!p->sent_by)
        return true;
    req->method = "POST";
    req->limit = SENT_PIECE;
    req->body = w.at;
    int why = known ? form_body(b, &from, p->sent_by, true, b->reload || b->hops, &w) : FORM_LOST;
    if (why) {
        form_wipe(b);
        alert(b, form_why(why));
        return false;
    }
    req->length = (size_t)(w.at - (const char *)req->body);
    return true;
}

/* As os_http_read into the piece. The cookies come first and go to the jar. */
static int form_read(browser_t *b, os_http_meta_t *meta)
{
    char *piece = b->work.in.piece;
    int n = os_http_read(piece, PIECE_SIZE, meta);
    if (n > 0 && b->cookies_due) {
        b->cookies_due = false;
        jar_answer(&b->jar, b->loading.url, piece, (size_t)n);
        erase(piece, (size_t)n);
        n = os_http_read(piece, PIECE_SIZE, meta);
    }
    if (n > 0 && moved(meta)) {
        piece[n] = 0;
        b->foreign = b->foreign || !starts(piece, "https://") || !same_site(b->loading.url, piece);
    }
    return n;
}

/* A picture or a sheet gets the cookies of the page when it is from the same site, so that what
 * only its members see is there. Once a redirect has led to another site they stay here, and no
 * answer to such a request sets any. */
static void part_cookies(browser_t *b, os_http_t *req)
{
    form_writer_t w = form_writer(b);
    b->foreign = (b->hops && b->foreign) || !same_site(b->now.url, req->url);
    if (b->foreign)
        return;
    write_cookies(b, &w, req->url, false);
    if (w.at == b->work.form.out)
        return;
    write_raw(&w, "", 1);
    req->headers = b->work.form.out;
}

/* A new page is asked for. */
static void form_visit(browser_t *b)
{
    b->serial += b->serial == 255 ? 2 : 1;
    b->loading.serial = b->serial;
    b->foreign = b->mode == READ_VIEW && !b->reload && !same_site(b->now.url, b->loading.url);
    typed_secrets(&b->typed);
}

/* Before the form goes to where `loading` leads, the reader has to agree. */
static void form_ask(browser_t *b, const web_page_t *from)
{
    b->mode = ASK_VIEW;
    b->elsewhere = !same_part(host_of(from->url), host_of(b->loading.url));
}

/* The answer leads on. True when the reader has to agree first: with 307 and 308 the form goes
 * there again. Any other redirect is followed without it. */
static bool form_moved(browser_t *b, int status)
{
    web_page_t from;
    if (status != 307 && status != 308) {
        b->loading.sent_by = 0;
        typed_secrets(&b->typed);
    }
    if (!b->loading.sent_by || !form_page(b, &from))
        return false;
    form_ask(b, &from);
    return true;
}

/* A form that a site did not take comes back with the reason, as a page. */
static bool form_refused(const browser_t *b, int status)
{
    return b->loading.sent_by && status >= 400 && status < 500;
}

/* Press the button that is selected, or with `again` the one that led to this page. */
static void form_send(browser_t *b, bool again)
{
    char button[ADDRESS];
    web_page_t page, *p = &b->loading;
    stop_job(b);
    b->reload = again;
    b->was_home = false;
    uint16_t link = again ? b->now.sent_by : b->now.link;
    if (!form_page(b, &page) || !form_record_at(&page, link, button) || *button != BUTTON ||
        (again && page.serial != b->typed.page)) {
        form_alert(b, T(FORM_LOST));
        return;
    }
    typed_page(&b->typed, page.serial);
    bool post = button[1] & POSTS;
    part_t action = record_text(button, 0);
    form_writer_t w = form_writer(b);
    int why = form_body(b, &page, link, post, again, &w);
    size_t size = w.at ? (size_t)(w.at - b->work.form.out) : 0;
    *p = (web_page_t){.sent_by = post ? link : 0};
    if (!post)
        action.n = (size_t)(scan_byte(action.p, action.p + action.n, '?') - action.p);
    if (!why && !post && action.n + 1 + size >= sizeof p->url)
        why = FORM_LONG;
    if (!why) {
        memcpy(p->url, action.p, action.n);
        if (!post) {
            p->url[action.n] = '?';
            memcpy(p->url + action.n + 1, b->work.form.out, size);
        }
    }
    form_wipe(b);
    /* The page may come from the card of a stranger, and the address decides where a form goes. */
    if (!why && !starts(p->url, "https://"))
        why = FORM_LOST;
    if (why) {
        form_alert(b, form_why(why));
        return;
    }
    b->serial += b->serial == 255 ? 2 : 1;
    p->serial = b->serial;
    b->foreign = !same_site(page.url, p->url);
    b->status = b->hops = 0;
    form_ask(b, &page);
    if (!again && !b->elsewhere)
        request_page(b);
}

/* ---- Cookies that stay ---- */

static bool cookies_save(browser_t *b)
{
    if (!b->jar.changed)
        return true;
    size_t n = jar_pack(&b->jar, b->work.in.piece);
    bool saved = true;
    if (n)
        saved = os_save("cookies", b->work.in.piece, n);
    else if (os_load("cookies", b->work.in.piece, 1))
        os_forget("cookies");
    erase(b->work.in.piece, sizeof b->work.in.piece);
    b->jar.changed = !saved;
    return saved;
}

static void cookies_load(browser_t *b)
{
    jar_unpack(&b->jar, b->work.in.piece, os_load("cookies", b->work.in.piece, JAR_SAVED));
    erase(b->work.in.piece, sizeof b->work.in.piece);
}

enum { KEEP_SITE, FORGET_SITE, FORGET_ALL, COOKIE_ROWS };

static void cookies_open(browser_t *b)
{
    b->was_home = b->mode == HOME_VIEW;
    stop_job(b);
    b->mode = COOKIE_VIEW;
    b->work.form.chosen = b->was_home ? FORGET_ALL : KEEP_SITE;
    os_typing(false);
}

static void cookies_key(browser_t *b, const os_key_t *k)
{
    part_t site = b->was_home ? (part_t){"", 0} : site_of(host_of(b->now.url));
    int first = b->was_home ? FORGET_ALL : KEEP_SITE, *chosen = &b->work.form.chosen;
    if (arrow(k->code) || k->code == OS_KEY_TAB)
        *chosen = first + step(*chosen - first, arrow(k->code) < 0 ? -1 : 1, COOKIE_ROWS - first);
    else if (k->code == OS_KEY_ENTER && k->kind == OS_PRESS) {
        bool keep = *chosen == KEEP_SITE && !jar_keeps(&b->jar, site);
        if (*chosen == KEEP_SITE)
            jar_keep(&b->jar, site, keep);
        else if (*chosen == FORGET_SITE)
            jar_forget(&b->jar, site);
        else {
            erase(&b->jar, sizeof b->jar);
            b->jar.changed = true;
        }
        if (!cookies_save(b) || (keep && !jar_keeps(&b->jar, site))) {
            jar_keep(&b->jar, site, false);
            alert(b, T(KEEP_FAIL));
            b->about = b->was_home ? b->field : b->now.url;
        }
    }
}

/* ---- Filling in ---- */

/* What was typed into the control with this number. */
static const char *typed_here(browser_t *b, uint16_t number)
{
    return b->typed.page == b->now.serial ? typed_text(&b->typed, number) : NULL;
}

/* Choose one of several by its number: a button of its group or a line of its list. The others lose
 * their mark. */
static void form_choose(browser_t *b, char kind, uint16_t from, uint16_t chosen)
{
    records_t r;
    uint16_t link = 0;
    const web_page_t *page = &b->now;
    part_t name = record_text(b->target, 0);
    const char *s = NULL;
    if (records_from(&r, page->file, page->links, from, b->work.form.window))
        s = records_next(&r, &link);
    while (s && (s = records_next(&r, &link)) && *s != FORM_END &&
           (kind == RADIO || *s == OPTION)) {
        if (*s != kind || record_number(s) == chosen ||
            (kind == RADIO && !same_part(record_text(s, 0), name)))
            continue;
        typed_set(&b->typed, kind, record_number(s), s[1] & TICKED ? "" : NULL);
    }
    typed_set(&b->typed, kind, chosen, "1");
}

static void pick_open(browser_t *b)
{
    records_t r;
    uint16_t link = 0;
    const web_page_t *page = &b->now;
    b->mode = PICK_VIEW;
    b->work.form.options = b->work.form.chosen = 0;
    if (!records_from(&r, page->file, page->links, page->link, b->work.form.window))
        return;
    records_next(&r, &link);
    bool found = false;
    for (const char *s; b->work.form.options < OPTIONS && (s = records_next(&r, &link)) &&
                        is_record(s) && *s == OPTION;) {
        const char *mine = typed_here(b, record_number(s));
        if (!found && (mine ? *mine : s[1] & TICKED)) {
            b->work.form.chosen = b->work.form.options;
            found = true;
        }
        b->work.form.option[b->work.form.options++] = link;
    }
}

/* The record of line `i` of the list, with its words in `says`. */
static char *pick_line(browser_t *b, int i, char says[64], bool *on)
{
    char *s = b->work.form.window;
    says[0] = 0;
    *on = false;
    if (!form_record_at(&b->now, b->work.form.option[i], s)) {
        memset(s, 0, RECORD_HEAD + 1);
        s[1] = OFF;
        return s;
    }
    part_t text = record_text(s, s[1] & NAMED ? 1 : 0);
    const char *mine = typed_here(b, record_number(s));
    snprintf(says, 64, "%.*s", (int)text.n, text.p);
    while (*says && !valid_utf8(says, strlen(says)))
        says[strlen(says) - 1] = 0;
    *on = mine ? *mine : s[1] & TICKED;
    return s;
}

static void pick_key(browser_t *b, const os_key_t *k)
{
    bool many = b->target[1] & MANY, on;
    char says[64], all[64] = "";
    const char *line;
    int *chosen = &b->work.form.chosen, count = b->work.form.options;
    uint16_t list = record_number(b->target);
    if (arrow(k->code) || k->code == OS_KEY_TAB) {
        *chosen = step(*chosen, arrow(k->code) < 0 ? -1 : 1, count);
        return;
    }
    if (k->code == OS_KEY_ESC) {
        show_rows(b);
        return;
    }
    if ((k->code != OS_KEY_ENTER && k->code != ' ') || k->kind != OS_PRESS || !count ||
        (line = pick_line(b, *chosen, says, &on))[1] & OFF)
        return;
    uint16_t number = record_number(line);
    typed_page(&b->typed, b->now.serial);
    if (!many) {
        form_choose(b, OPTION, b->now.link, number);
        typed_set(&b->typed, SELECT, list, says);
        show_rows(b);
        return;
    }
    typed_set(&b->typed, OPTION, number, on ? "" : "1");
    for (int i = 0; i < count; i++) {
        pick_line(b, i, says, &on);
        if (on && strlen(all) + strlen(says) + 3 < sizeof all) {
            strcat(all, *all ? ", " : "");
            strcat(all, says);
        }
    }
    typed_set(&b->typed, SELECT, list, all);
}

/* What a field is for: its own words, or the row above it, or the name that the site gave it. */
static void edit_label(browser_t *b, char *out, size_t cap)
{
    const web_row_t *row = b->row;
    part_t says = record_text(b->target, 1);
    for (int i = 1; !says.n && i < b->visible; i++)
        if (row[i].spans && row[i].span[0].link == b->now.link && row[i - 1].style != FIELD_TEXT)
            says = (part_t){row[i - 1].text, strlen(row[i - 1].text)};
    if (!says.n || (unsigned char)*says.p < ' ')
        says = record_text(b->target, 0);
    snprintf(out, cap, "%.*s", (int)says.n, says.p);
}

static void edit_open(browser_t *b)
{
    edit_label(b, b->work.form.says, sizeof b->work.form.says);
    const char *mine = typed_here(b, record_number(b->target));
    part_t value = record_text(b->target, 2);
    bool here = b->typed.page == b->now.serial;
    int room = TYPED - (here ? b->typed.used - (mine ? (int)strlen(mine) + 4 : 0) : 0) - 3;
    b->work.form.room = room;
    if (room < 2 || (!mine && (int)value.n >= room)) {
        form_alert(b, T(FORM_LONG));
        return;
    }
    if (mine)
        strcpy(b->work.form.text, mine);
    else {
        memcpy(b->work.form.text, value.p, value.n);
        b->work.form.text[value.n] = 0;
    }
    b->work.form.shows = false;
    b->mode = EDIT_VIEW;
    os_typing(true);
}

static void edit_key(browser_t *b, const os_key_t *k)
{
    char *text = b->work.form.text;
    bool area = *b->target == AREA, control = k->held & OS_CTRL;
    bool next = k->code == OS_KEY_TAB || (k->code == OS_KEY_ENTER && (!area || control));
    if (next || k->code == OS_KEY_ESC) {
        if (k->kind != OS_PRESS)
            return;
        /* A longer text is not lost by leaving it. */
        if (next || area) {
            typed_page(&b->typed, b->now.serial);
            typed_set(&b->typed, *b->target, record_number(b->target), text);
        }
        erase(text, sizeof b->work.form.text);
        show_rows(b);
        /* On to the next field or the button, so Enter twice sends a search. */
        if (next && b->mode == READ_VIEW)
            next_link(b, k->code == OS_KEY_TAB && k->held & OS_SHIFT ? -1 : 1);
    } else if (*b->target == SECRET && control && lower(k->code) == 's')
        b->work.form.shows = !b->work.form.shows;
    else
        edit(text, (size_t)b->work.form.room, k, area);
}

/* Enter on what is selected. False for a link. */
static bool form_enter(browser_t *b)
{
    if (!is_record(b->target))
        return false;
    stop_job(b);
    uint16_t number = record_number(b->target);
    bool on = b->target[1] & TICKED;
    const char *mine = typed_here(b, number);
    switch (*b->target) {
    case BUTTON:
        form_send(b, false);
        break;
    case SELECT:
        pick_open(b);
        break;
    case CHECK:
    case RADIO:
        on = !(mine ? *mine : on);
        typed_page(&b->typed, b->now.serial);
        if (*b->target == RADIO)
            form_choose(b, RADIO, record_form(b->target), number);
        else
            typed_set(&b->typed, CHECK, number, on ? "1" : "");
        show_rows(b);
        break;
    default:
        edit_open(b);
    }
    return true;
}

/* The keys of the screens in this file. */
static void form_key(browser_t *b, const os_key_t *k)
{
    if (b->mode == EDIT_VIEW)
        edit_key(b, k);
    else if (b->mode == PICK_VIEW)
        pick_key(b, k);
    else if (k->code == OS_KEY_ESC)
        restore(b);
    else if (b->mode == COOKIE_VIEW)
        cookies_key(b, k);
    else if (k->code == OS_KEY_ENTER && k->kind == OS_PRESS)
        request_page(b);
}
/* ---- On the page ---- */

/* Put what was typed into the rows on the screen. The card has only what the page came with. */
static void form_rows(browser_t *b)
{
    for (int i = 0; i < b->visible; i++)
        for (int k = 0; k < b->row[i].spans; k++) {
            web_row_t *r = &b->row[i];
            web_span_t *span = &r->span[k];
            char *t = r->text + span->from;
            int size = span->to - span->from;
            if (*t == IS_BUTTON || size < 1 + DIGITS || control_bytes(t) != size)
                continue;
            uint16_t number = number_at(t + 1);
            const char *mine = typed_here(b, number);
            if (!mine)
                continue;
            if (*t == IS_ON || *t == IS_OFF)
                *t = *mine ? IS_ON : IS_OFF;
            else if (*t == IS_CHOSEN || *t == IS_RADIO)
                *t = *mine ? IS_CHOSEN : IS_RADIO;
            else if (*mine || *t != HAS_HINT) {
                bool secret = *typed_at(&b->typed, number) == SECRET;
                size_t n = 1 + DIGITS, room = sizeof r->text - span->from - 1;
                if (*t != HAS_LIST)
                    *t = HAS_TEXT;
                while (*mine) {
                    const char *end = next_char(mine);
                    const char *c = secret ? "•" : *mine == '\n' ? " " : mine;
                    size_t more = secret ? 3 : (size_t)(end - mine);
                    if (n + more > room)
                        break;
                    memcpy(t + n, c, more);
                    n += more;
                    mine = end;
                }
                t[n] = 0;
                span->to = (uint8_t)(span->from + n);
            }
        }
}
#pragma GCC pop_options
