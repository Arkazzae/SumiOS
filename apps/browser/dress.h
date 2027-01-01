/* A page in its own colours. The HTML stays in the file of the page, so that the page can be laid
 * out again when its style sheets have arrived, or when the reader wants the plain look back. In
 * the file follow the map of names, what there is to know about the sheets, about both looks and
 * about the scripts, and then rows, sheets, scripts and pictures in the order they came.
 *
 * The first look needs no waiting: it has what the page itself says. Sheets come after it, one at
 * a time, while somebody reads, and the pictures after them. */
#pragma once

enum {
    SHEET_LIMIT = 192 << 10,
    SCRIPT_LIMIT = 768 << 10, /* One of them, and all of a page. */
    SCRIPTS_LIMIT = 2 << 20,
    LAY_PIECES = 32, /* Of LAY_SIZE in one draw, so that keys do not wait. */
    LAY_SLICE = 256,
    LAY_WORK = 200000, /* Names compared in one draw. */
};
/* Variables of sheets are read twice, because one may need another from a later sheet. While the
 * page is fitted, the style of each of its tags goes on a tape, and the rows need nothing else. */
enum { VARIABLES, VARIABLES_AGAIN, RULES, FITTING, ROWS };
enum { PLAIN_LOOK = 1, OWN_LOOK = 2 }; /* In web_page_t.known. */
enum { LOOK_SIZE = offsetof(web_page_t, pictures) + 1 };

/* What the file says about one sheet, one script or the data that a script asked for. */
typedef struct {
    uint32_t from, size;
    uint16_t status; /* Of data that came, or 0. */
    bool data;
    char type[29];
    char url[ADDRESS];
} sheet_t;

/* The scripts are those from SHEETS on, behind both looks. */
static uint32_t sheet_place(const web_page_t *p, int i)
{
    return p->map + CSS_MAP + (uint32_t)i * sizeof(sheet_t) + (i < SHEETS ? 0 : 2 * LOOK_SIZE);
}

static bool sheet_read(const web_page_t *p, int i, sheet_t *sheet)
{
    return os_seek(p->file, sheet_place(p, i)) &&
           os_read(p->file, sheet, sizeof *sheet) == sizeof *sheet &&
           memchr(sheet->url, 0, sizeof sheet->url);
}

static bool sheet_write(const web_page_t *p, int i, const sheet_t *sheet)
{
    return os_seek(p->file, sheet_place(p, i)) && os_write(p->file, sheet, sizeof *sheet);
}

static uint32_t look_place(const web_page_t *p, int i)
{
    return p->map + CSS_MAP + SHEETS * sizeof(sheet_t) + (uint32_t)i * LOOK_SIZE;
}

/* Where the first thing goes that does not have its place. */
static uint32_t free_place(const web_page_t *p)
{
    return sheet_place(p, SHEETS + SCRIPTS);
}

/* Where the rows, addresses and pictures of its look are. */
static bool look_write(web_page_t *p)
{
    p->known |= p->worn ? OWN_LOOK : PLAIN_LOOK;
    return os_seek(p->file, look_place(p, p->worn)) && os_write(p->file, p, LOOK_SIZE);
}

static bool look_read(web_page_t *p, bool worn)
{
    int rows = 0;
    p->worn = worn;
    if (!os_seek(p->file, look_place(p, worn)) || os_read(p->file, p, LOOK_SIZE) != LOOK_SIZE)
        return false;
    for (int i = 0; i < PARTS; i++)
        rows += p->part[i].rows;
    return rows && rows == p->count && p->body >= 0 && p->body <= rows && p->pictures <= PICTURES;
}

static bool pictures_write(const web_page_t *p, const web_picture_t *table)
{
    size_t bytes = p->pictures * sizeof *table;
    return !bytes || (os_seek(p->file, p->table) && os_write(p->file, table, bytes));
}

/* --- Laying a page out --- */

static void survey_start(html_t *h, web_page_t *p);
static bool survey_end(html_t *h, web_page_t *p);

/* The tape begins behind everything else in the file, and then the rows follow. */
static bool tape_turn(void *context)
{
    lay_t *l = context;
    os_file_t *f = l->html.page->file;
    bool fine =
        os_seek(f, l->tape) && (l->css.replay ? os_read(f, l->css.tape, CSS_TAPE) == CSS_TAPE
                                              : os_write(f, l->css.tape, CSS_TAPE));
    l->tape += CSS_TAPE;
    return fine;
}

/* The HTML of `b->loading` is in its file. Make rows of it, a step at a time. */
static bool lay_start(browser_t *b, bool worn)
{
    lay_t *l = &b->work.lay;
    web_page_t *p = &b->loading;
    l->worn = worn;
    l->round = !worn ? ROWS : p->arrived ? VARIABLES : FITTING;
    l->sheet = -1;
    l->begun = l->survey = false;
    l->at = l->left = 0;
    l->tape = l->tape_from = p->end;
    memset(&l->css, 0, sizeof l->css);
    l->css.turn = tape_turn;
    l->css.context = l;
    l->css.pool = l->html.desk.pool;
    l->css.map = l->html.desk.map;
    l->css.words = (int)(sizeof l->html.desk.pool / sizeof *l->html.desk.pool);
    return !worn ||
           (os_seek(p->file, p->map) && os_read(p->file, l->html.desk.map, CSS_MAP) == CSS_MAP);
}

/* The HTML is there and nobody looked at it. Finding its names and sheets and fitting it is then
 * one reading. Which rules it needs is not known yet, so each tag meets all that the page brings.
 * With more than a few hundred of them it is faster to read the page again. */
static void lay_survey(browser_t *b)
{
    lay_t *l = &b->work.lay;
    b->loading.end = free_place(&b->loading);
    lay_start(b, false);
    l->survey = true;
    if (b->plain)
        return;
    l->worn = true;
    l->round = FITTING;
    l->css.map = NULL;
    l->css.pool += SHEET_WORDS;
    l->css.words = RULE_WORDS;
}

/* The HTML from its start. */
static void lay_page(browser_t *b)
{
    lay_t *l = &b->work.lay;
    web_page_t *p = &b->loading;
    if (l->survey)
        survey_start(&l->html, p);
    else
        html_start(&l->html, p);
    p->rows = (p->end + 511) & ~511u;
    l->begun = true;
    l->at = p->source;
    l->left = p->map - p->source;
    if (!l->worn)
        return;
    l->html.css = &l->css;
    l->html.fitting = l->round == FITTING;
    css_page(&l->css, INK, PAPER, LINK);
}

static flow_t lay_end(browser_t *b)
{
    lay_t *l = &b->work.lay;
    css_t *c = &l->css;
    web_page_t *p = &b->loading;
    if (l->survey) {
        if (!survey_end(&l->html, p))
            return FAILED;
        if (!l->worn || p->vain || c->crowded)
            return lay_start(b, l->worn && !p->vain) ? GOES_ON : FAILED;
        l->survey = false;
    }
    if (l->round == FITTING) {
        /* A page that hides most of what it has waits for a script. Show everything then. */
        enum { MOST = 4 };
        c->show = c->hidden / MOST > l->html.shown;
        p->with = p->arrived;
        p->vain = !c->matters;
        /* No style that matters, so it is a plain page, at least until the next sheet. */
        l->worn = c->matters;
        p->styled = c->matters || p->got < p->sheets;
        if (l->worn)
            css_rewind(c);
        p->end = l->tape;
        l->tape = l->tape_from;
        l->round = ROWS;
        l->begun = false;
        return GOES_ON;
    }
    finish_t end = html_finish(&l->html);
    if (end == HTML_FAILED)
        return FAILED;
    if (l->worn && (end == HTML_BUILT || !p->count)) {
        /* It is made by its scripts, or nothing but hidden text. */
        l->worn = p->styled = l->begun = false;
        return GOES_ON;
    }
    return look_write(p) ? ENDED : FAILED;
}

/* The next part of the source, or what follows after it. */
static flow_t lay_next(browser_t *b)
{
    lay_t *l = &b->work.lay;
    web_page_t *p = &b->loading;
    if (l->round >= FITTING) {
        if (l->begun)
            return lay_end(b);
        lay_page(b);
        return l->left ? GOES_ON : lay_end(b);
    }
    css_sheet(&l->css);
    if (++l->sheet == p->got) {
        l->round = (int8_t)(l->round == VARIABLES && !l->css.vars ? RULES : l->round + 1);
        l->sheet = -1;
        return GOES_ON;
    }
    sheet_t sheet;
    if (!sheet_read(p, l->sheet, &sheet))
        return FAILED;
    l->css.keep = l->round == RULES;
    l->at = sheet.from;
    l->left = sheet.size;
    return GOES_ON;
}

static flow_t lay_step(browser_t *b)
{
    lay_t *l = &b->work.lay;
    css_t *c = &l->css;
    flow_t flow = GOES_ON;
    uint32_t work = c->work;
    for (int i = 0; i < LAY_PIECES && flow == GOES_ON && c->work - work < LAY_WORK; i++) {
        if (!l->left) {
            flow = lay_next(b);
            continue;
        }
        size_t n = l->left < LAY_SIZE ? l->left : LAY_SIZE;
        if (!os_seek(b->loading.file, l->at) || os_read(b->loading.file, l->piece, n) != n)
            return FAILED;
        if (l->round < FITTING)
            css_feed(c, l->piece, (int)n);
        else {
            size_t k = 0;
            for (size_t more; k < n && c->work - work < LAY_WORK; k += more) {
                more = n - k < LAY_SLICE ? n - k : LAY_SLICE;
                html_feed(&l->html, l->piece + k, (int)more);
            }
            n = k;
            if (l->html.error || c->broken)
                return FAILED;
        }
        l->at += n;
        l->left -= n;
    }
    return flow;
}

/* Before the HTML arrives. It only goes to the file, and a look through it finds the names and the
 * sheets. */
static void survey_start(html_t *h, web_page_t *p)
{
    html_start(h, p);
    memset(h->desk.map, 0, sizeof h->desk.map);
    css_mark(h->desk.map, css_literal('t', "html"));
    css_mark(h->desk.map, css_literal('t', "body"));
    h->survey = true;
}

static bool survey_end(html_t *h, web_page_t *p)
{
    p->sheets = h->sheets;
    p->styled = h->dressed || h->sheets;
    p->vain = !h->dressed; /* Only a sheet can make a difference. */
    p->end = free_place(p);
    p->named = h->named;
    bool ok = os_seek(p->file, p->map) && os_write(p->file, h->desk.map, CSS_MAP);
    for (int i = 0; i < SHEETS + h->named && ok; i++) {
        sheet_t sheet = {0};
        if (i >= SHEETS)
            strcpy(sheet.url, h->desk.script[i - SHEETS]);
        else if (i < h->sheets)
            strcpy(sheet.url, h->desk.sheet[i]);
        ok = sheet_write(p, i, &sheet);
    }
    return ok;
}

/* --- Fetching the sheets and scripts of the page that is open --- */

/* Which of them comes now. */
static int coming(const browser_t *b)
{
    return b->script ? SHEETS + b->now.asked : b->now.got;
}

/* Takes no more of them. */
static void coming_ends(browser_t *b)
{
    if (b->script)
        b->now.asked = b->now.named;
    else
        b->now.got = b->now.sheets;
}

/* It is in the file at `from`, or there is nothing of it. */
static void sheet_end(browser_t *b, uint32_t from, uint32_t size)
{
    web_page_t *p = current(b);
    sheet_t sheet;
    stop_job(b);
    if (size && sheet_read(p, coming(b), &sheet)) {
        sheet.from = from;
        sheet.size = size;
        if (sheet_write(p, coming(b), &sheet)) {
            p->end = from + size;
            p->arrived += !b->script;
        }
    }
    if (b->script) {
        p->asked++;
        p->code += size;
    } else
        p->got++;
}

/* A script that asks for data hears how the server answered. */
static void data_answer(browser_t *b, const os_http_meta_t *meta)
{
    web_page_t *p = current(b);
    sheet_t sheet;
    if (!b->data || !sheet_read(p, coming(b), &sheet))
        return;
    sheet.status = meta->status;
    copy_text(sheet.type, sizeof sheet.type, meta->type);
    sheet_write(p, coming(b), &sheet);
}

/* No more of it comes. Rules stand on their own, so the start of a sheet is a shorter one. That of
 * a script or of data is none. */
static void sheet_cut(browser_t *b)
{
    data_answer(b, &(os_http_meta_t){0});
    sheet_end(b, current(b)->end, b->zipped || b->script ? 0 : b->packed);
}

/* A sheet can name another one. It waits for its turn behind those of the page. */
static void sheet_import(void *context, const char *name)
{
    browser_t *b = context;
    web_page_t *p = current(b);
    sheet_t more = {0};
    if (p->sheets < SHEETS && address(more.url, b->loading.url, name) &&
        sheet_write(p, p->sheets, &more))
        p->sheets++;
}

/* Only to find the others that it names. */
static void sheet_scan(browser_t *b, css_t *c)
{
    memset(c, 0, sizeof *c);
    c->import = sheet_import;
    c->context = b;
    css_sheet(c);
}

static void sheet_ask(browser_t *b)
{
    web_page_t *p = current(b);
    os_http_t req = {
        .url = b->loading.url, .method = "GET", .limit = PIECE_SIZE, .flags = OS_HTTP_GZIP};
    part_cookies(b, &req);
    int e = os_http_stream(&req, PAGE_LIMIT);
    form_wipe(b);
    b->packed = 0;
    b->zipped = false;
    if (!b->script)
        sheet_scan(b, &b->work.in.to.css);
    if (e == OS_PENDING)
        b->job = SHEET;
    else if (e == OS_OFFLINE)
        p->still = true;
    else
        sheet_end(b, 0, 0); /* The page reads well without it, so this is no alarm. */
}

/* All of it is there, or as much as a sheet may have. */
static void sheet_whole(browser_t *b)
{
    const web_page_t *p = current(b);
    unpack_t *u = &b->work.unpack;
    if (!b->zipped)
        sheet_end(b, p->end, b->packed);
    else if (unpack_start(u, p->file, p->end, b->packed, b->script ? SCRIPT_LIMIT : SHEET_LIMIT)) {
        stop_job(b);
        u->sheet = !b->script;
        if (u->sheet)
            sheet_scan(b, &u->css);
        b->job = UNPACKING;
    } else
        sheet_cut(b);
}

static void sheet_unpack(browser_t *b)
{
    unpack_t *u = &b->work.unpack;
    flow_t flow = unpack_step(u);
    uint32_t from = current(b)->end + b->packed;
    if (flow == ENDED && !(b->script && u->cut))
        sheet_end(b, from, u->to - from);
    else if (flow != GOES_ON)
        sheet_cut(b);
}

/* Whether that is what was asked for. Data can be anything. */
static bool good_answer(const browser_t *b, const os_http_meta_t *meta)
{
    if (b->data)
        return meta->status >= 200;
    return meta->status >= 200 && meta->status < 300 &&
           (b->script ? !starts(meta->type, "text/html")
                      : !*meta->type || starts(meta->type, "text/css"));
}

static void sheet_comes(browser_t *b, int64_t now)
{
    web_page_t *p = current(b);
    os_http_meta_t meta = {0};
    int n = os_http_read(b->work.in.piece, PIECE_SIZE, &meta);
    if (n == OS_PENDING) {
        if (now - b->heard > PATIENCE)
            sheet_cut(b);
        return;
    }
    b->heard = now;
    if (n == OS_OFFLINE) {
        stop_job(b);
        p->still = true;
    } else if (moved(&meta)) {
        b->job = IDLE;
        if (follow(b, n, 5))
            sheet_ask(b);
        else {
            os_cancel();
            sheet_end(b, 0, 0);
        }
    } else if (n < 0 || !good_answer(b, &meta))
        sheet_cut(b);
    else if (b->packed + (uint32_t)n > (b->script ? SCRIPT_LIMIT : SHEET_LIMIT))
        b->script ? sheet_cut(b) : sheet_whole(b);
    else if (!n) {
        data_answer(b, &meta);
        sheet_whole(b);
    } else if (!os_seek(p->file, p->end + b->packed) ||
               !os_write(p->file, b->work.in.piece, (size_t)n)) {
        stop_job(b);
        coming_ends(b);
    } else {
        if (!b->packed)
            b->zipped = is_gzip(b->work.in.piece, n);
        b->packed += (uint32_t)n;
        if (!b->zipped && !b->script)
            css_feed(&b->work.in.to.css, b->work.in.piece, n);
    }
}

/* --- The look of the page that is open --- */

/* The last row that starts at `source` or before it. Each part of the page has its rows in order.
 */
static int row_at(const web_page_t *p, uint32_t source)
{
    int row = 0, above = 0;
    uint32_t nearest = 0;
    for (int i = 0; i < PARTS; i++) {
        const web_part_t *part = &p->part[i];
        int from = 0, to = part->rows;
        uint32_t found = 0;
        while (from < to) {
            int middle = (from + to) / 2;
            uint32_t at = 0;
            if (!os_seek(p->file, p->rows + (uint32_t)(part->from + middle) * sizeof(web_row_t)) ||
                os_read(p->file, &at, sizeof at) != sizeof at)
                return 0;
            if (at <= source) {
                from = middle + 1;
                found = at;
            } else
                to = middle;
        }
        if (from && found >= nearest) {
            nearest = found;
            row = above + from - 1;
        }
        above += part->rows;
    }
    return row;
}

/* A picture that is there stays, whatever the page looks like now. */
static void keep_pictures(const browser_t *b, web_picture_t *table, int count)
{
    int before = b->now.pictures;
    for (int i = 0; i < count; i++)
        for (int k = 0; k < before; k++) {
            const web_picture_t *had = &b->picture[k];
            web_picture_t *v = &table[i];
            if (had->name != v->name || had->state == WAITING || v->rows != had->rows)
                continue;
            v->w = had->w;
            v->h = had->h;
            v->file = had->file;
            v->size = had->size;
            v->state = had->state == DRAWING && had->paper != v->paper ? STALE : had->state;
            break;
        }
}

/* Whether two addresses, or two controls of forms, are the same one in two looks of a page. */
static bool same_target(const char *a, const char *b)
{
    return is_record(a) && is_record(b) ? record_number(a) == record_number(b) : !strcmp(a, b);
}

/* `b->loading` is the same page in the look that was wanted. Show it where somebody reads. */
static void look_take(browser_t *b)
{
    web_page_t *p = current(b), *made = &b->loading;
    web_picture_t table[PICTURES];
    char target[ADDRESS];
    if (!made->count || !pictures_read(made, table)) {
        made->file = NULL;
        cache_lost(b);
        return;
    }
    int held = 0, row, top = p->top;
    for (int i = b->visible - 1; p->link && i >= 0; i--)
        for (int k = 0; k < b->row[i].spans; k++)
            held = b->row[i].span[k].link == p->link ? i : held;
    const web_row_t *r = &b->row[held];
    bool untouched = !p->link && (!top || top == p->body), still = p->still;
    uint32_t source = r->source, name = r->picture ? b->picture[r->picture - 1].name : 0;
    int part = r->part;
    strcpy(target, p->link ? b->target : "");

    keep_pictures(b, table, made->pictures);
    made->still = still || !pictures_write(made, table);
    *p = *made;
    made->file = NULL;
    memcpy(b->picture, table, sizeof table);

    row = untouched ? p->body : row_at(p, source);
    for (int i = 0; name && i < p->pictures; i++)
        if (table[i].name == name && part < table[i].rows) {
            row = table[i].row + part;
            break;
        }
    p->link = 0;
    p->top = untouched ? row : row - held;
    scroll(b, 0);
    /* The same link has another number here. */
    for (int i = 0; *target && b->mode == READ_VIEW && i < b->visible; i++) {
        r = &b->row[(held + i) % b->visible];
        for (int k = 0; k < r->spans; k++)
            if (r->span[k].link && read_target(p, r->span[k].link, b->target) &&
                same_target(b->target, target)) {
                aim(b, r->span[k].link);
                return;
            }
    }
    b->target[0] = 0;
}

/* Whether the page waits for a sheet or for another look. */
static bool undressed(const browser_t *b)
{
    const web_page_t *p = &b->now;
    if (p->image)
        return false;
    if (!p->styled || b->plain)
        return p->worn;
    return (p->got < p->sheets && !p->still) || p->with != p->arrived || !(p->worn || p->vain);
}

/* Asks for the next sheet or script. */
static void sheet_next(browser_t *b, bool script, int64_t now)
{
    sheet_t sheet;
    b->script = script;
    b->hops = 0;
    b->heard = now;
    if (sheet_read(current(b), coming(b), &sheet)) {
        b->data = sheet.data;
        strcpy(b->loading.url, sheet.url);
        sheet_ask(b);
    } else
        coming_ends(b);
}

/* Starts the next thing that takes the page into the look that is wanted. */
static void dress(browser_t *b, int64_t now)
{
    web_page_t *p = current(b), *made = &b->loading;
    bool own = p->styled && !b->plain;
    if (own && p->got < p->sheets && !p->still) {
        sheet_next(b, false, now);
        return;
    }
    bool there = own ? p->known & OWN_LOOK && p->with == p->arrived : p->known & PLAIN_LOOK;
    *made = *p;
    if (there ? !look_read(made, own) : !lay_start(b, own)) {
        made->file = NULL;
        cache_lost(b);
    } else if (there)
        look_take(b);
    else
        b->job = LAYING;
}

static void lay_on(browser_t *b)
{
    flow_t flow = lay_step(b);
    if (flow == GOES_ON)
        return;
    b->job = IDLE;
    if (flow == ENDED)
        look_take(b);
    else {
        b->loading.file = NULL;
        cache_lost(b);
    }
}
