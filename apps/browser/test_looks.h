/* Forms on pages in their own colours, what a late sheet and another look do to them, and who gets
 * the cookies of a page for its pictures and sheets. */
#pragma once

/* A field, its hint and a button can be read on any background, and their edge can be seen. */
static void tints(void)
{
    float ink = 21, hint = 21, edge = 21;
    for (unsigned ground = 0; ground < 65536; ground += 7)
        for (int button = 0; button < 2; button++) {
            tint_t t = form_tint((uint16_t)ground, NULL, button);
            float stands = css_contrast(t.paper, (uint16_t)ground);
            float line = css_contrast(t.edge, (uint16_t)ground);
            ink = css_contrast(t.ink, t.paper) < ink ? css_contrast(t.ink, t.paper) : ink;
            hint = css_contrast(t.faint, t.paper) < hint ? css_contrast(t.faint, t.paper) : hint;
            stands = line > stands && (!button || stands < 1.3f) ? line : stands;
            edge = stands < edge ? stands : edge;
        }
    CHECK(ink >= 4.5f && hint >= 3 && edge >= 1.3f);
}

static const char club[] =
    "<title>Harbour club</title><link rel=stylesheet href=/club.css><h1>Harbour club</h1>"
    "<form action=/in method=post class=card><p><input name=user placeholder='Your name'>"
    "<p><input type=password name=pass placeholder=Password><p><input type=checkbox name=stay "
    "value=1><label>Stay signed in</label><p><button class=go name=go value=1>Sign in</button> "
    "<a href=/help>Help</a></form>";
static const char club_night[] =
    "body{background:#0d1b2a;color:#dfe7ef}a{color:#7cc4ff}.go{background:#ffb703;color:#222}";
static const char club_day[] =
    "body{background:#e6efe4;color:#22331f}h1{color:#1e6b52}a{color:#1e6b52}input{background:#fff;"
    "color:#111}.go{background:#1e6b52;color:#fff;border-radius:4px}";

/* The text in the row of the selected control. */
static const char *held_text(void)
{
    for (int i = 0; i < mind->visible; i++)
        for (int k = 0; k < mind->row[i].spans; k++)
            if (mind->row[i].span[k].link == current(mind)->link)
                return mind->row[i].text + mind->row[i].span[k].from;
    return "";
}

static void open_club(const char *css)
{
    fresh();
    stage_type("club.example");
    stage_http_text(200, "text/html", club);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->job, SHEET);
    if (!css)
        return;
    stage_http_text(200, "text/css", css);
    get_dressed();
    CHECK(current(mind)->worn);
}

/* What was typed stays when the sheet of the page comes late, and so does what is selected. */
static void late_sheet(void)
{
    open_club(NULL);
    press(OS_KEY_TAB);
    CHECK_EQ(*mind->target, LINE);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, EDIT_VIEW);
    CHECK_EQ(mind->job, IDLE); /* It shares the memory, so the sheet waits. */
    stage_type("Ala");
    press(OS_KEY_TAB);
    CHECK_EQ(*mind->target, SECRET);
    press(OS_KEY_ENTER);
    stage_type("Tajne7");
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER); /* Tick the box. */
    CHECK_EQ(*held_text(), IS_ON);
    press(OS_KEY_UP);
    CHECK(strstr(held_text(), "•"));
    stage_wait(300);
    CHECK_EQ(mind->job, SHEET);
    CHECK(!strcmp(sent(), "https://club.example/club.css"));
    uint16_t number = record_number(mind->target);
    stage_http_text(200, "text/css", club_night);
    get_dressed();
    CHECK(current(mind)->worn);
    CHECK(*mind->target == SECRET && record_number(mind->target) == number);
    CHECK(strstr(held_text(), "••••••"));
    CHECK(stage_picture("form-night"));
    /* And in the plain look, and back again. */
    for (int i = 0; i < 2; i++) {
        press('c');
        get_dressed();
        CHECK_EQ(current(mind)->worn, i);
        CHECK(*mind->target == SECRET && record_number(mind->target) == number);
        CHECK(strstr(held_text(), "••••••"));
    }
    press(OS_KEY_DOWN);
    CHECK_EQ(*held_text(), IS_ON);
    press(OS_KEY_TAB);
    CHECK_EQ(*mind->target, BUTTON);
    stage_http_text(200, "text/html", "<p>Hello");
    press(OS_KEY_ENTER);
    const os_http_t *r = stage_http_sent(NULL);
    static const char want[] = "user=Ala&pass=Tajne7&stay=1&go=1";
    CHECK(r->length == sizeof want - 1 && !memcmp(r->body, want, r->length));
    CHECK(!left_over("Tajne7"));
    /* Back, in its colours again, without the password. */
    press(OS_KEY_ESC);
    get_dressed();
    CHECK(current(mind)->worn);
    press(OS_KEY_UP);
    press(OS_KEY_UP);
    CHECK(*mind->target == SECRET && *held_text() == HAS_HINT);
}

static void daylight(void)
{
    open_club(club_day);
    CHECK(stage_picture("form-day"));
    /* On blue the frame of what is selected keeps a white edge. */
    open_club("body{background:#0b57d0;color:#fff}input,button{background:#0b57d0;color:#fff}");
    press(OS_KEY_TAB);
    CHECK(stage_picture("form-blue"));
}

/* The page with a style, for found() and sends() in test_forms.h. */
static void worn_forms(const char *css, const char *page, int step)
{
    wear(css, page, step);
    release(&read_page.file);
    read_page = dressed;
    dressed.file = NULL;
    reader = lay.html;
}

static bool on_page(const char *words)
{
    web_row_t row;
    for (int i = 0; i < read_page.count; i++)
        if (read_rows(&read_page, i, 1, &row) && strstr(row.text, words))
            return true;
    return false;
}

/* The same rows come out, with the same places in the source, however the page arrives. */
static void same_rows(int worn, bool first)
{
    static web_row_t was[2][30];
    web_row_t rows[30] = {0};
    CHECK(read_page.count <= 30 && read_rows(&read_page, 0, read_page.count, rows));
    if (first)
        memcpy(was[worn], rows, sizeof rows);
    CHECK(!memcmp(was[worn], rows, sizeof rows));
}

/* What a style hides is no field on the page, and is sent as it came. */
static void hidden_controls(void)
{
    static const char page[] =
        "<script>if (a < b) hide('.trap');</script><!-- > a comment > --><form action=/in "
        "method=post data-of='something that nobody reads and that is longer than sixteen bytes'>"
        "<p>Name <input name=user value=Ala>"
        "<div class=trap>Leave empty<input name=mail value=''><input type=checkbox name=ad checked>"
        "<input type=checkbox name=no><select name=s><option>a<option selected>b</select>"
        "<textarea name=t>x</textarea><button name=b value=1>Hidden</button></div>"
        "<p><input type=checkbox class=own name=stay value=1 checked> Stay with us for a long time"
        "</form><p>After the form";
    static const char want[] = "user=Ala&mail=&ad=on&s=b&t=x&b=1&stay=1";
    int why;
    typed = (typed_t){0};
    for (int step = 1; step < 300; step = step * 3 + 1) {
        worn_forms(".trap,.own{display:none}", page, step);
        same_rows(1, step == 1);
        CHECK(has(LINE, 0, "user||Ala") && *found(LINE, 1) == '?');
        CHECK(has(SILENT, 0, "mail|") && has(SILENT, 1, "ad|on") && *found(SILENT, 2) == '?');
        CHECK(!on_page("Leave") && !on_page("Hidden") && on_page("After"));
        CHECK(on_page((char[]){IS_ON, 0}) && *found(BUTTON, 1) == '?');
        /* The only button is a hidden one. It stands at the end of the form and is the one sent. */
        CHECK(on_page("\v") && !strcmp(sends(0, true, &why), want) && why == FORM_GOOD);
        CHECK(read_forms(page, (size_t)step));
        same_rows(0, step == 1);
        CHECK(on_page("Hidden") && !strcmp(sends(0, true, &why), want) && why == FORM_GOOD);
    }
    /* Text in a field that lies outside of a form is text of the page, and names for a field that
     * only a script shows are not. */
    for (int worn = 0; worn < 2; worn++) {
        static const char loose[] = "<textarea name=t>Notes to read</textarea><p>Field<form><input "
                                    "name=q list=l></form><datalist id=l><option>Warsaw</datalist>";
        if (worn)
            worn_forms("p{color:red}", loose, 5);
        else
            read_forms(loose, 5);
        CHECK(on_page("Notes to read") && on_page("Field"));
        CHECK(has(LINE, 0, "q||"));
    }
}

/* Whatever a page says, its two looks agree on the controls, on their numbers and on what is sent.
 */
static void both_looks(void)
{
    static const char *const tags[] = {
        "<form class=x ", "<form ",   "method=post", ">",           "<input ",     "type=",
        "hidden",         "password", "radio",       "checkbox",    "name=",       "value=",
        "a",              "b",        "\"",          "<select ",    "<option ",    "selected",
        "</select>",      "<button ", "</button>",   "<textarea ",  "</textarea>", "</form>",
        "class=x",        "class=y",  "class=z",     "<div class=x>", "</div>",    "<p class=y>",
        "&amp;",          " ",        "multiple",    "<p>",         "<a href=x>",  "</a>",
        "submit",         "image",    "=",           "words",       "checked",     "<ul><li>",
        "style='display:none'", "readonly", "disabled", "<b>",      "</b>",        "<svg>",
        "</svg>",         "<label>",  "<table><tr><td>", "</table>"};
    static const char css[] = ".x{display:none}.y{color:red;background:#123}.z{display:inline}"
                              "input{background:#222;color:#eee}";
    static char page[6000], links[ADDRESS_SPACE], body[sizeof mind->work.form.out + 1];
    int rounds = rounds_wanted(2000), same = 0;
    for (int i = 0; i < rounds; i++) {
        size_t n = 0;
        for (unsigned k = chance(5) + 1; k; k--)
            n += noise(page + n, 1000, tags, sizeof tags / sizeof *tags);
        for (char *p = page; p < page + n; p++)
            *p = *p ? *p : ' ';
        int step = chance(3) ? (int)chance(300) + 1 : (int)n + 1, why[2];
        worn_forms(css, page, step);
        int saved = reader.saved;
        memcpy(links, reader.links, sizeof links);
        static char worn_body[sizeof body];
        uint16_t pressed = *found(BUTTON, 0) == BUTTON ? record_number(found(BUTTON, 0)) : 0;
        typed = (typed_t){0};
        strcpy(worn_body, sends(0, true, &why[1]));
        CHECK(read_forms(page, (size_t)step));
        int which = 0;
        while (*found(BUTTON, which) == BUTTON && record_number(found(BUTTON, which)) != pressed)
            which++;
        strcpy(body, sends(which, true, &why[0]));
        if (!why[0] && !why[1]) {
            same++;
            CHECK(!strcmp(body, worn_body));
            if (strcmp(body, worn_body))
                printf("%s\n%s\n%s\n", page, body, worn_body);
        }
        for (const char *r = links; r < links + saved; r += strlen(r) + 1)
            for (const char *o = reader.links; is_record(r) && o < reader.links + reader.saved;
                 o += strlen(o) + 1) {
                if (!is_record(o) || record_number(o) != record_number(r) || *o == FORM_END ||
                    *r == FORM_END)
                    continue;
                CHECK(*o == *r || *o == SILENT || *r == SILENT);
                /* The address of this page is another one in the two helpers. */
                CHECK(*r == FORM || *r == BUTTON ||
                      same_part(record_text(o, 0), record_text(r, 0)));
            }
    }
    CHECK(same > rounds / 20);
}

/* The address that was asked for last, and the cookies that went along. */
static bool went(const char *url, const char *cookies)
{
    const os_http_t *r = stage_http_sent(NULL);
    char line[200] = "";
    if (*cookies)
        snprintf(line, sizeof line, "Cookie: %s\r\n", cookies);
    bool fine = !strcmp(r->url, url) && !strcmp(r->headers, line);
    if (!fine)
        printf("%s\n%s", r->url, r->headers);
    return fine && !(r->flags & OS_HTTP_COOKIES);
}

/* A page is made of several files. Those of the same site get its cookies, and nobody else gets
 * any. None of them brings new ones. */
static void cookies_of_parts(void)
{
    static const char page[] =
        "<title>Album</title><link rel=icon href=/icon.png><link rel=stylesheet href=/a.css><link "
        "rel=stylesheet href=https://cdn.club.example/b.css><link rel=stylesheet "
        "href=https://other.example/c.css><p>One</p><img src=/img/1.jpg alt=One width=150 height=100>"
        "<img src=https://other.example/2.jpg alt=Two width=150 height=100><img src=/img/3.jpg "
        "alt=Three width=150 height=100>";
    fresh();
    stage_type("other.example");
    stage_http_cookies("spy=1; Path=/; SameSite=None; Secure\n");
    stage_http_text(200, "text/html", "<p>Other");
    press(OS_KEY_ENTER);
    press('n');
    stage_type("www.club.example/");
    stage_http_cookies("sid=7; Path=/; HttpOnly; SameSite=Strict\nall=1; Path=/; "
                       "Domain=club.example\nimg=2; Path=/img\n");
    stage_http_text(200, "text/html", page);
    press(OS_KEY_ENTER);
    int kept = mind->jar.used;
    CHECK(went("https://www.club.example/a.css", "sid=7; all=1"));
    /* A redirect to another site leaves them here, and one back does not bring them along. */
    stage_http_cookies("new=1; Path=/\n");
    stage_http_text(302, "", "https://other.example/a.css");
    stage_wait(60);
    CHECK(went("https://other.example/a.css", ""));
    stage_http_text(302, "", "https://www.club.example/a2.css");
    stage_wait(60);
    CHECK(went("https://www.club.example/a2.css", ""));
    stage_http_text(200, "text/css", "p{color:red}");
    stage_wait(100);
    /* Another computer of the same site, and then a redirect within the site. */
    CHECK(went("https://cdn.club.example/b.css", "all=1"));
    stage_http_text(302, "", "https://www.club.example/b.css");
    stage_wait(60);
    CHECK(went("https://www.club.example/b.css", "sid=7; all=1"));
    stage_http_text(200, "text/css", "p{color:#900}");
    stage_wait(100);
    CHECK(went("https://other.example/c.css", ""));
    /* And from another site to the one of the page. */
    stage_http_text(301, "", "https://www.club.example/c.css");
    stage_wait(60);
    CHECK(went("https://www.club.example/c.css", ""));
    stage_http_text(404, "", "");
    get_dressed();
    stage_wait(100);
    CHECK(went("https://www.club.example/img/1.jpg", "img=2; sid=7; all=1"));
    give_moon();
    stage_wait(1000);
    CHECK_EQ(mind->picture[0].state, PHOTO);
    CHECK(went("https://other.example/2.jpg", ""));
    stage_http_text(302, "", "https://www.club.example/img/2.jpg");
    stage_wait(100);
    CHECK(went("https://www.club.example/img/2.jpg", ""));
    give_moon();
    stage_wait(1000);
    CHECK(went("https://www.club.example/img/3.jpg", "img=2; sid=7; all=1"));
    stage_http_text(302, "", "https://other.example/3.jpg");
    stage_wait(100);
    CHECK(went("https://other.example/3.jpg", ""));
    give_moon();
    stage_wait(1000);
    press('b');
    stage_wait(300);
    CHECK(went("https://www.club.example/icon.png", ""));
    stage_http_text(404, "", "");
    stage_wait(300);
    CHECK_EQ(mind->jar.used, kept);
    stage_http_cookies("");
    /* Nothing of it stays in memory for the next one. */
    for (size_t i = 0; i < sizeof mind->work.form.out; i++)
        CHECK(memcmp(mind->work.form.out + i, "sid=7", 5) || i > sizeof mind->work.form.out - 5);
}

/* The answer to a form may come compressed, with cookies before it. */
static void packed_answer(void)
{
    open_club(club_day);
    press(OS_KEY_TAB);
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    stage_type("Tajne7");
    press(OS_KEY_ENTER);
    press(OS_KEY_TAB);
    CHECK_EQ(*mind->target, BUTTON);
    stage_http_cookies("sid=new; Path=/; HttpOnly\n");
    give_zipped("text/html", "<title>In</title><p>Hello again, hello again, hello again");
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(stage_http_sent(NULL)->flags, OS_HTTP_GZIP | OS_HTTP_COOKIES);
    CHECK(!strcmp(stage_http_sent(NULL)->method, "POST"));
    stage_wait(200);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strncmp(mind->row[0].text, "Hello again, hello", 18));
    CHECK(!left_over("Tajne7"));
    CHECK_EQ(jar_count(&mind->jar, site_of(host_of("https://club.example/"))), 1);
}

/* A form goes whole or not at all, and the reader hears which. */
static void long_forms(void)
{
    size_t most = 0;
    for (int size = 300; size <= 4600; size += 100) {
        char page[6000] = "<form method=post><button>Go</button>";
        for (int left = size; left > 0; left -= 300)
            sprintf(page + strlen(page), "<input type=hidden name=a value=%0*d>", 298, left);
        fresh();
        stage_type("club.example/long");
        stage_http_text(200, "text/html", page);
        press(OS_KEY_ENTER);
        press(OS_KEY_TAB);
        CHECK_EQ(*mind->target, BUTTON);
        press(OS_KEY_ENTER);
        const os_http_t *r = stage_http_sent(NULL);
        if (mind->mode == REQUEST_VIEW) {
            most = r->length;
            CHECK(!strcmp(r->method, "POST") && (int)r->length == (size + 299) / 300 * 301 - 1);
        } else
            CHECK(mind->mode == NOTICE_VIEW && mind->notice == T(FORM_LONG) &&
                  strcmp(r->method, "POST"));
    }
    CHECK(most >= 2900 && most < SENT_SIZE);
}

/* The page behind is only on the card, and somebody may have changed it. */
static void damaged_card(void)
{
    for (int way = 0; way < 4; way++) {
        open_club(club_day);
        stage_http_text(200, "text/html", "<p>Help</p>");
        stage_press(OS_KEY_TAB, OS_SHIFT);
        stage_wait(120);
        CHECK(!strcmp(mind->target, "https://club.example/help"));
        press(OS_KEY_ENTER);
        CHECK_EQ(mind->depth, 2);
        web_page_t behind;
        CHECK(page_behind(mind, 0, &behind) && !strcmp(behind.url, "https://club.example"));
        CHECK(!strcmp(behind.title, "Harbour club"));
        static char junk[2048];
        if (way == 3) { /* The address that the form goes to. */
            os_seek(behind.file, behind.links);
            size_t n = os_read(behind.file, junk, sizeof junk - 1);
            for (char *p = junk; p < junk + n; p += strlen(p) + 1)
                if (*p == BUTTON)
                    p[RECORD_HEAD + 4] = 'x';
            os_seek(behind.file, behind.links);
            os_write(behind.file, junk, n);
        } else if (way) { /* Its own address. */
            memset(junk, way == 1 ? 'x' : 0, sizeof junk);
            os_seek(behind.file, behind.end);
            os_write(behind.file, junk, NAMES);
        }
        stage_services(false);
        press(OS_KEY_ESC);
        bool whole = !way || way == 3;
        CHECK_EQ(mind->mode, whole ? READ_VIEW : NOTICE_VIEW);
        CHECK(whole || (mind->notice == T(CARD) && !mind->depth));
        if (way == 3) {
            stage_press(OS_KEY_TAB, OS_SHIFT);
            stage_wait(120);
            CHECK_EQ(*mind->target, BUTTON);
            press(OS_KEY_ENTER);
            CHECK(mind->mode == NOTICE_VIEW && mind->notice == T(FORM_LOST));
        }
        CHECK(strcmp(stage_http_sent(NULL)->method, "POST"));
        press(OS_KEY_ESC);
        stage_services(true);
    }
    /* Without room for its address the page behind is given up, and the new one stays. */
    open_club(club_day);
    stage_card_space(0);
    put_behind(mind);
    CHECK(!mind->depth && !mind->now.file);
    stage_card_space(1 << 20);
}

static void form_looks(void)
{
    tints();
    late_sheet();
    daylight();
    hidden_controls();
    both_looks();
    release(&read_page.file);
    release(&dressed.file);
    cookies_of_parts();
    packed_answer();
    long_forms();
    damaged_card();
}
