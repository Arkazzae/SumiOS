/* Forms and cookies. Included by test.c, which has begin(), fresh(), press() and sent(). */
#pragma once

/* ---- The jar ---- */

static jar_t jar;

static void eat(const char *url, const char *cookie)
{
    jar_take(&jar, url, cookie, cookie + strlen(cookie), utc());
}

static const char *goes(const char *url, bool foreign, bool post)
{
    static char line[COOKIE_LINE + 1];
    line[jar_line(&jar, line, sizeof line, url, foreign, post)] = 0;
    return line;
}

#define GOES(url, want) CHECK(!strcmp(goes(url, false, false), want))

static void owners(void)
{
    static const char *const site[][2] = {
        {"www.example.org", "example.org"},
        {"example.org", "example.org"},
        {"a.b.site.co.uk", "site.co.uk"},
        {"site.com.pl", "site.com.pl"},
        {"www.allegro.pl", "allegro.pl"},
        {"www.wp.pl", "www.wp.pl"}, /* Short, so it might be a name for many. */
        {"wp.pl", "wp.pl"},
        {"ala.github.io", "ala.github.io"},
        {"github.io", "github.io"},
        {"www.ala.github.io", "ala.github.io"},
        {"x.com", "x.com"},
        {"mail.ec2.amazonaws.com", "mail.ec2.amazonaws.com"},
        {"10.0.0.1", "10.0.0.1"},
        {"co.uk", "co.uk"},
    };
    for (unsigned i = 0; i < sizeof site / sizeof *site; i++) {
        part_t s = site_of((part_t){site[i][0], strlen(site[i][0])});
        CHECK(same_part(s, (part_t){site[i][1], strlen(site[i][1])}));
    }
    CHECK(same_site("https://a.shop.example/x", "https://shop.example:8443/"));
    CHECK(!same_site("https://a.co.uk/", "https://b.co.uk/"));
    CHECK(!same_site("https://a.pages.dev/", "https://b.pages.dev/"));
}

static void dates(void)
{
    static const struct {
        const char *text;
        int64_t at;
    } good[] = {
        {"Thu, 01 Jan 1970 00:00:00 GMT", 0},
        {"Wed, 21 Oct 2015 07:28:00 GMT", 1445412480},
        {"Wednesday, 21-Oct-15 07:28:00 GMT", 1445412480},
        {"Wed Oct 21 07:28:00 2015", 1445412480},
        {"21 oct 2015 7:28:0", 1445412480},
        {"Sat, 29-Feb-2020 23:59:59 GMT", 1583020799},
    };
    static const char *const bad[] = {"",
                                      "tomorrow",
                                      "21 Oct 2015",
                                      "07:28:00 2015",
                                      "32 Oct 2015 07:28:00",
                                      "21 Oct 2015 24:00:00",
                                      "21 Oct 1600 07:28:00",
                                      "21 Okt 2015 07:28:00",
                                      "21 Oct 20155 07:28:00",
                                      "99999999999 Oct 2015 1:1:1"};
    int64_t at;
    for (unsigned i = 0; i < sizeof good / sizeof *good; i++) {
        at = -1;
        CHECK(cookie_date(good[i].text, good[i].text + strlen(good[i].text), &at));
        CHECK_EQ(at, good[i].at);
    }
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++)
        CHECK(!cookie_date(bad[i], bad[i] + strlen(bad[i]), &at));
    stage_time(&(os_time_t){2026, 12, 17, 3, 14, 5, 0, 60}); /* In Warsaw. */
    CHECK_EQ(utc(), 1797512700);
}

static void cookie_rules(void)
{
    const char *www = "https://www.site.example/shop/list?a=/b/";
    jar = (jar_t){0};
    eat(www, "  id = 7 ; Path=/");
    eat(www, "deep=1");
    eat(www, "wide=w; Domain=.SITE.example; Path=/");
    GOES(www, "deep=1; id=7; wide=w");
    GOES("https://www.site.example/shop", "deep=1; id=7; wide=w");
    GOES("https://www.site.example/shopping", "id=7; wide=w");
    GOES("https://site.example/", "wide=w");
    GOES("https://a.b.site.example:8443/", "wide=w");
    GOES("https://notsite.example/", "");
    GOES("https://site.example.org/", "");
    /* The same name again takes the place of the old one. */
    eat(www, "id=8; Path=/; HttpOnly");
    GOES("https://www.site.example/", "id=8; wide=w");
    /* Both ways to take one back, and Max-Age is stronger than Expires. */
    eat(www, "id=; Path=/; Expires=Thu, 01 Jan 1970 00:00:00 GMT");
    GOES("https://www.site.example/", "wide=w");
    eat(www,
        "wide=; Domain=site.example; Path=/; Max-Age=0; Expires=Fri, 01 Jan 2100 00:00:00 GMT");
    GOES("https://www.site.example/", "");
    eat(www, "a=1; path=/; max-age=60; expires=Thu, 01 Jan 1970 00:00:00 GMT");
    eat(www, "b=2; path=/; max-age=-5");
    eat(www, "c=3; path=/; max-age=later");
    GOES("https://www.site.example/", "a=1; c=3");
    stage_time(&(os_time_t){2026, 12, 17, 3, 14, 8, 1, 60});
    GOES("https://www.site.example/", "c=3");
    stage_time(NULL);
    eat(www, "d=4; path=/; max-age=60");
    eat(www, "e=5; path=/; expires=Thu, 01 Jan 1970 00:00:00 GMT");
    GOES("https://www.site.example/", "a=1; c=3; d=4");
    stage_time(&(os_time_t){2026, 12, 17, 3, 14, 5, 0, 60});

    /* Nobody gets to set one for a stranger or for everybody. */
    jar = (jar_t){0};
    static const char *const refused[] = {
        "a=1; Domain=other.example",
        "a=1; Domain=example",
        "a=1; Domain=shop.www.site.example",
        "a=1; Domain=ite.example",
        "a=1; Domain=com",
        "nothing",
        "=1",
        "  =1",
        "a=1\r\nX: y",
        "a=1\n",
        "a=\x01",
        "a\x7f=1",
        "a=1; SameSite=None",
        "__Secure-a=1",
        "__Host-a=1; Secure",
        "__HOST-a=1; Secure; Path=/shop",
        "__host-a=1; Path=/",
        "__Host-a=1; Secure; Path=/; Domain=www.site.example",
    };
    for (unsigned i = 0; i < sizeof refused / sizeof *refused; i++) {
        eat(www, refused[i]);
        CHECK_EQ(jar.used, 0);
    }
    eat("https://a.co.uk/", "a=1; Domain=co.uk");
    eat("https://a.github.io/", "a=1; Domain=github.io");
    eat("https://a.s3.amazonaws.com/", "a=1; Domain=s3.amazonaws.com");
    eat("https://10.0.0.1/", "a=1; Domain=0.0.1");
    CHECK_EQ(jar.used, 0);
    eat("https://www.wp.pl/", "a=1; Domain=wp.pl");
    GOES("https://www.wp.pl/", "a=1");
    GOES("https://poczta.wp.pl/", "");
    eat("https://github.io/", "b=1; Domain=github.io");
    GOES("https://github.io/", "b=1");
    GOES("https://a.github.io/", "");
    eat(www, "__Host-s=1; Secure; Path=/");
    eat(www, "__Secure-s=2; Secure; Path=/; Domain=site.example");
    GOES("https://www.site.example/", "__Host-s=1; __Secure-s=2");

    /* From another site: Strict never, Lax only to read, None always. */
    jar = (jar_t){0};
    eat(www, "s=1; Path=/; SameSite=Strict");
    eat(www, "l=2; Path=/; SameSite=Lax");
    eat(www, "d=3; Path=/");
    eat(www, "n=4; Path=/; SameSite=None; Secure");
    CHECK(!strcmp(goes(www, false, true), "s=1; l=2; d=3; n=4"));
    CHECK(!strcmp(goes(www, true, false), "l=2; d=3; n=4"));
    CHECK(!strcmp(goes(www, true, true), "n=4"));
}

static void cookie_limits(void)
{
    char text[2200];
    jar = (jar_t){0};
    eat("https://kept.example/", "sid=secret; Path=/; HttpOnly");
    jar_keep(&jar, site_of(host_of("https://kept.example/")), true);
    eat("https://small.example/", "one=1; Path=/");
    /* A site that sets a thousand pushes out its own. */
    for (int i = 0; i < 1000; i++) {
        snprintf(text, sizeof text, "n%d=%0*d; Path=/", i, i % 90 + 1, i);
        eat("https://a.greedy.example/", text);
        CHECK(jar.used <= JAR_SIZE);
    }
    GOES("https://kept.example/", "sid=secret");
    GOES("https://small.example/", "one=1");
    CHECK(strlen(goes("https://a.greedy.example/", false, false)) < COOKIE_LINE);
    snprintf(text, sizeof text, "big=%0999d; Path=/", 1);
    int before = jar.used;
    eat("https://big.example/", text);
    CHECK_EQ(jar.used, before);
    snprintf(text, sizeof text, "big=%0900d; Path=/", 1);
    eat("https://big.example/", text);
    CHECK_EQ(strlen(goes("https://big.example/", false, false)), 904);
    GOES("https://kept.example/", "sid=secret");

    /* Saved and back: only the site that is kept. */
    char saved[JAR_SAVED];
    size_t n = jar_pack(&jar, saved);
    CHECK(n > 1 && n < 100);
    jar_t other;
    CHECK(jar_unpack(&other, saved, n));
    jar = other;
    GOES("https://kept.example/", "sid=secret");
    CHECK_EQ(jar_count(&jar, site_of(host_of("https://kept.example/"))), 1);
    CHECK_EQ(jar_count(&jar, site_of(host_of("https://small.example/"))), 0);
    CHECK(crumb(&jar, crumb(&jar, 0).size).until == utc() + 30 * DAY);
    /* Any changed byte gives a good jar or none. A new line never gets into a header. */
    for (size_t i = 0; i < n; i++)
        for (int v = 0; v < 256; v++) {
            char was = saved[i];
            saved[i] = (char)v;
            if (jar_unpack(&jar, saved, n))
                CHECK(!strpbrk(goes("https://kept.example/", false, false), "\r\n"));
            saved[i] = was;
        }
    for (size_t i = 0; i < n; i++)
        CHECK(!jar_unpack(&jar, saved, i) || jar.used == i - 1);
    CHECK(jar_unpack(&jar, saved, n));
    jar_keep(&jar, site_of(host_of("https://kept.example/")), false);
    CHECK_EQ(jar_pack(&jar, saved), 0);
    jar_forget(&jar, site_of(host_of("https://www.kept.example/")));
    CHECK_EQ(jar.used, 0);
}

/* ---- What a page says ---- */

static html_t reader;
static web_page_t read_page;

/* Reads `page` in pieces of `step` bytes. What stands among the links then is in `reader`. */
static bool read_forms(const char *page, size_t step)
{
    release(&read_page.file);
    read_page = (web_page_t){.file = os_open("", OS_TEMP), .url = "https://site.example/a/b"};
    memset(&reader, 0, sizeof reader);
    html_start(&reader, &read_page);
    for (size_t n = strlen(page); n; page += step, n -= step) {
        step = step < n ? step : n;
        html_feed(&reader, page, (int)step);
    }
    return html_finish(&reader);
}

static const char *found(char kind, int which)
{
    for (const char *r = reader.links; r < reader.links + reader.saved; r += strlen(r) + 1)
        if (*r == kind && !which--)
            return r;
    return "?????";
}

/* The record with its texts parted by bars. */
static bool has(char kind, int which, const char *want)
{
    char text[1200];
    strcpy(text, found(kind, which) + RECORD_HEAD);
    for (char *p = text; *p; p++)
        *p = *p == US ? '|' : *p;
    if (strcmp(text, want))
        printf("%c %d is \"%s\", want \"%s\"\n", kind, which, text, want);
    return !strcmp(text, want);
}

static typed_t typed;

/* What pressing button `which` sends. */
static const char *sends(int which, bool post, int *why)
{
    static char out[sizeof mind->work.form.out + 1], window[RECORD_ROOM + 1];
    const char *button = found(BUTTON, which);
    form_writer_t w = {.at = out, .limit = out + sizeof out - 1};
    records_t r;
    *why = FORM_LOST;
    if (records_from(&r, read_page.file, read_page.links, record_form(button), window))
        *why = form_write(&r, &typed, record_form(button), (uint16_t)(button - reader.links + 1),
                          post, false, &w);
    *(w.at ? w.at : out) = 0;
    return out;
}

static void controls(void)
{
    static const char page[] =
        "<input name=outside><select><option>Lone</select>"
        "<form action='../in?x=1#top' method=POST>"
        "<input type=hidden name=tok value='a&amp;b=\"1\"&#10;c'><input type=hidden name=_charset_>"
        "<input name=who placeholder='Your &quot;name&quot;' value='Ala &lt;3 ż'><INPUT "
        "TYPE=Password NAME=pw VALUE=leak>"
        "<label><input type=checkbox name=on checked> Yes</label><input type=checkbox name=off "
        "value=v>"
        "<input type=radio name=r value=1 checked><input type=radio name=r value=2 checked>"
        "<input type=radio name=q value=3>"
        "<input type=text name=trap style='display: none'><input name=fix value=F readonly>"
        "<input name=gone value=G disabled><input placeholder='No name'>"
        "<select name=one><option value=''>None<option value=b selected>B &amp; "
        "<b>C</b><option>Last</select>"
        "<select name=def><option disabled value=x>X</option><option> Two  words </option></select>"
        "<select name=many multiple><option value=1 selected>One<option value=2>Two<option value=3 "
        "selected>Three</select>"
        "<textarea name=say placeholder=Say>\nA < B </b> &amp;\r\nnext</textarea>"
        "<button type=button>Script</button><button name=go value='1 "
        "2'><svg><path/></svg><b>Send</b> it</button>"
        "<input type=submit name=alt value='Other way' formaction=/other formmethod=get>"
        "<input type=image name=pic alt=Map></form><p>After</p>";
    for (size_t step = 1; step < 60; step = step * 2 + 1) {
        CHECK(read_forms(page, step));
        CHECK(has(FORM, 0, "https://site.example/in?x=1"));
        CHECK(has(SILENT, 0, "tok|a&b=\"1\"\nc"));
        CHECK(has(SILENT, 1, "_charset_|UTF-8"));
        CHECK(has(LINE, 0, "who|Your \"name\"|Ala <3 ż"));
        CHECK(has(SECRET, 0, "pw||"));
        CHECK(has(CHECK, 0, "on|on") && found(CHECK, 0)[1] & TICKED);
        CHECK(has(CHECK, 1, "off|v") && !(found(CHECK, 1)[1] & TICKED));
        CHECK(!(found(RADIO, 0)[1] & TICKED) && found(RADIO, 1)[1] & TICKED);
        CHECK(has(SILENT, 2, "trap|") && has(SILENT, 3, "fix|F"));
        CHECK(has(OPTION, 0, "|None") && has(OPTION, 1, "b|B & C") && has(OPTION, 2, "Last"));
        CHECK(has(OPTION, 4, "Two words") && found(OPTION, 4)[1] & TICKED);
        CHECK(has(AREA, 0, "say|Say|A < B </b> &\nnext"));
        CHECK(has(BUTTON, 0, "https://site.example/in?x=1|go|1 2"));
        CHECK(has(BUTTON, 1, "https://site.example/other|alt|Other way") &&
              !(found(BUTTON, 1)[1] & POSTS));
        int why;
        typed = (typed_t){0};
        CHECK(!strcmp(sends(0, true, &why),
                      "tok=a%26b%3D%221%22%0D%0Ac&_charset_=UTF-8&who=Ala+%3C3+%C5%BC&pw=&on=on&r="
                      "2&trap=&fix=F&one=b"
                      "&def=Two+words&many=1&many=3&say=A+%3C+B+%3C%2Fb%3E+%26%0D%0Anext&go=1+2"));
        CHECK_EQ(why, FORM_GOOD);
        CHECK(strstr(sends(2, true, &why), "&pic.x=0&pic.y=0"));
        sends(1, false, &why);
        CHECK_EQ(why, FORM_SECRET);
        char all[4000] = "";
        web_row_t row;
        os_seek(read_page.file, 0);
        for (int i = 0;
             i < read_page.count && os_read(read_page.file, &row, sizeof row) == sizeof row; i++)
            strcat(strcat(all, row.text), "|");
        CHECK(!strstr(all, "leak") && !strstr(all, "No name") && !strstr(all, "outside"));
        CHECK(strstr(all, "Lone|") && strstr(all, "Script") && strstr(all, "\vSend it\f") &&
              strstr(all, "After|"));
    }
}

static void odd_forms(void)
{
    int why;
    /* No button, no end, and an end inside. */
    CHECK(read_forms("<form action=''><input name=q value=1>", 7));
    CHECK(has(BUTTON, 0, "https://site.example/a/b||"));
    CHECK(!strcmp(sends(0, false, &why), "q=1"));
    CHECK(read_forms("<form action='#'><textarea name=t>never ends</form><p>x", 7));
    CHECK(has(AREA, 0, "t||never ends</form><p>x"));
    CHECK(read_forms("<form><select name=s><option>a<input name=i "
                     "value=2><button>Go</form><form><input name=z></form>",
                     5));
    CHECK(!strcmp(sends(0, false, &why), "s=a&i=2"));
    CHECK(!strcmp(sends(1, false, &why), "z="));
    /* What cannot be sent is not sent, and the page says so. */
    static const char *const files[] = {
        "<form method=post enctype=multipart/form-data><input name=a><input type=submit></form>",
        "<form method=post><input type=file name=f><input type=submit></form>"};
    for (int i = 0; i < 2; i++) {
        CHECK(read_forms(files[i], 9));
        CHECK(reader.rows[0].style == NOTE_TEXT &&
              !strncmp(reader.rows[0].text, T(FORM_FILES), 12));
        sends(0, true, &why);
        CHECK_EQ(why, FORM_FILES);
    }
    static const char *const others[] = {
        "<form action='mailto:a@b.example'><input name=a></form>",
        "<form method=dialog><button>OK</button></form>",
        "<form method=post enctype=text/plain><button>OK</button></form>",
        "<form><button formaction='javascript:x()'>OK</button></form>"};
    for (int i = 0; i < 4; i++) {
        CHECK(read_forms(others[i], 9));
        sends(0, true, &why);
        CHECK_EQ(why, FORM_OTHER);
    }
    /* Too long in any way: never a shorter value than the page has. */
    static char page[40000];
    for (int i = 0; i < 4; i++) {
        static const char *const part[] = {
            "<form><input type=hidden name=h value='%0*d'><button>Go</button></form>",
            "<form><input name=h value='%0*d'><button>Go</button></form>",
            "<form><textarea name=h>%0*d</textarea><button>Go</button></form>",
            "<form><select name=s><option value=%0*d>x</select><button>Go</button></form>"};
        snprintf(page, sizeof page, part[i], 2000, 1);
        CHECK(read_forms(page, 100));
        sends(0, true, &why);
        CHECK_EQ(why, FORM_LONG);
    }
    strcpy(page, "<form>");
    for (int i = 0; i <= FIELDS; i++)
        strcat(page, "<input type=hidden name=a value=1>");
    strcat(page, "<button>Go</button>");
    CHECK(read_forms(page, 999));
    sends(0, true, &why);
    CHECK_EQ(why, FORM_LONG);
    /* More than the memory for links has room for. */
    strcpy(page, "<form>");
    for (int i = 0; i < 80; i++)
        snprintf(page + strlen(page), 480, "<input type=hidden name=a value='%0420d'>", i);
    strcat(page, "<button>Go</button></form>");
    CHECK(read_forms(page, 1000));
    sends(0, true, &why);
    CHECK(why != FORM_GOOD);
}

/* ---- On the screen ---- */

static const char login[] =
    "<title>Sign in</title><h1>Sign in</h1><form action=/in method=post><input type=hidden "
    "name=csrf value=x7>"
    "<p>Name</p><input name=user value=ala><p>Password</p><input type=password name=pass>"
    "<p><input type=checkbox name=stay value=1> Stay signed in</p><button>Sign in</button></form>";

static void go_to(const char *address, const char *page)
{
    press('n');
    stage_type(address);
    stage_http_text(200, "text/html", page);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
}

/* Nowhere: not in the memory of the app nor in the files of its pages. */
static bool left_over(const char *word)
{
    size_t n = strlen(word);
    for (size_t i = 0; i + n <= sizeof *mind; i++)
        if (!memcmp((const char *)mind + i, word, n))
            return true;
    for (int i = 0; i < mind->depth; i++) {
        static char file[200000];
        web_page_t page = mind->now;
        CHECK(i == mind->depth - 1 || page_behind(mind, i, &page));
        os_seek(page.file, 0);
        size_t size = os_read(page.file, file, sizeof file);
        for (size_t k = 0; k + n <= size; k++)
            if (!memcmp(file + k, word, n))
                return true;
    }
    return false;
}

static void fill_in(void)
{
    press(OS_KEY_TAB); /* The name. */
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, EDIT_VIEW);
    stage_type("Tajne7&=");
}

static void sign_in(void)
{
    fresh();
    press(OS_KEY_ESC);
    begin();
    stage_type("site.example/login");
    stage_http_cookies("seen=1; Path=/\ntrack=2; Domain=.example\n");
    stage_http_text(200, "text/html", login);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(stage_http_sent(NULL)->flags == (OS_HTTP_COOKIES | OS_HTTP_GZIP) &&
          !stage_http_sent(NULL)->length);
    CHECK_EQ(stage_http_sent(NULL)->headers[0], 0);
    CHECK(stage_picture("form"));
    fill_in();
    CHECK(stage_picture("password"));
    stage_press('s', OS_CTRL);
    CHECK(mind->work.form.shows);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK_EQ(*mind->target, CHECK); /* On to the next one. */
    CHECK(!left_over("Tajne7&=") || typed_at(&mind->typed, 0) == NULL);
    press(OS_KEY_ENTER);
    press(OS_KEY_TAB);
    CHECK_EQ(*mind->target, BUTTON);
    CHECK(stage_picture("filled"));
    stage_http_cookies("sid=abc; Path=/; HttpOnly; Secure; SameSite=Lax\n");
    stage_http_text(303, "", "https://site.example/home");
    press(OS_KEY_ENTER);
    const os_http_t *r = stage_http_sent(NULL);
    /* The redirect was followed without the form. */
    CHECK(!strcmp(r->method, "GET") && !strcmp(r->url, "https://site.example/home"));
    CHECK(!strcmp(r->headers, "Cookie: seen=1; sid=abc\r\n"));
    CHECK(!left_over("Tajne7"));
    stage_http_text(200, "text/html", "<p>Hello, Ala</p>");
    stage_wait(200);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK_EQ(current(mind)->sent_by, 0);
    /* Back shows what was typed, without the password and without a request. */
    stage_services(false);
    press(OS_KEY_ESC);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(stage_http_sent(NULL)->url, "https://site.example/home"));
    bool dots = false, ticked = false;
    for (int i = 0; i < VISIBLE; i++) {
        dots = dots || strstr(mind->row[i].text, "•");
        ticked = ticked || *mind->row[i].text == IS_ON;
    }
    CHECK(!dots && ticked);
    stage_services(true);
}

static void posted(void)
{
    fresh();
    stage_type("site.example/login");
    stage_http_text(200, "text/html", login);
    press(OS_KEY_ENTER);
    fill_in();
    press(OS_KEY_ENTER);
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, REQUEST_VIEW);
    const os_http_t *r = stage_http_sent(NULL);
    CHECK(!strcmp(r->method, "POST") && !strcmp(r->url, "https://site.example/in"));
    CHECK(!strcmp(
        r->headers,
        "Content-Type: application/x-www-form-urlencoded\r\nOrigin: https://site.example\r\n"));
    static const char want[] = "csrf=x7&user=ala&pass=Tajne7%26%3D";
    CHECK(r->length == sizeof want - 1 && !memcmp(r->body, want, r->length));
    CHECK(!left_over("Tajne7%26"));
    /* 307 and 308 would send it again, so the reader decides. */
    stage_http_text(307, "", "https://login.other.example/in");
    stage_wait(100);
    CHECK_EQ(mind->mode, ASK_VIEW);
    CHECK(stage_picture("ask"));
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, REQUEST_VIEW);
    r = stage_http_sent(NULL);
    CHECK(!strcmp(r->url, "https://login.other.example/in") && r->length == sizeof want - 1);
    CHECK(!strstr(r->headers, "Origin"));
    /* A refusal comes as a page, with the reason. */
    stage_http_text(422, "text/html", "<p>Wrong password</p>");
    stage_wait(100);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(mind->row[0].text, "Wrong password"));
    CHECK(!left_over("Tajne7"));
    /* To load it again the password would be needed. */
    press('r');
    CHECK_EQ(mind->mode, NOTICE_VIEW);
    CHECK(!strcmp(mind->notice, T(FORM_LOST)));
    press(OS_KEY_ESC);

    /* Without a password the same form can go again, after a question. */
    go_to("site.example/vote",
          "<form action=/vote method=post><input name=n value=5><button>Vote</button></form>");
    press(OS_KEY_TAB);
    press(OS_KEY_TAB);
    stage_http_text(200, "text/html", "<p>Thank you</p>");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(current(mind)->sent_by);
    stage_http_text(200, "text/html", "<p>Twice</p>");
    press('r');
    CHECK_EQ(mind->mode, ASK_VIEW);
    press(OS_KEY_ESC);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(mind->row[0].text, "Thank you"));
    int depth = mind->depth;
    press('r');
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK_EQ(mind->depth, depth);
    CHECK(!strcmp(mind->row[0].text, "Twice"));
    r = stage_http_sent(NULL);
    CHECK(!strcmp(r->method, "POST") && r->length == 3 && !memcmp(r->body, "n=5", 3));
    /* A form that was left unsent keeps no password when another page opens. */
    go_to("site.example/login", login);
    fill_in();
    press(OS_KEY_ENTER);
    CHECK(left_over("Tajne7&="));
    press('n');
    press(OS_KEY_ESC);
    go_to("site.example/b", "<p>b</p>");
    CHECK(!left_over("Tajne7"));
    /* Nor when it is closed. */
    go_to("site.example/login", login);
    fill_in();
    press(OS_KEY_ENTER);
    CHECK(left_over("Tajne7&="));
    press(OS_KEY_ESC);
    CHECK(mind->mode == READ_VIEW && !strcmp(mind->row[0].text, "b"));
    CHECK(!left_over("Tajne7"));
}

static void searches(void)
{
    fresh();
    stage_type("site.example/");
    stage_http_text(200, "text/html",
                    "<form action=/find?old=1><input name=q placeholder='Search the site'>"
                    "<select name=in><option value=a>All<option value=t>Titles</select>"
                    "<input type=submit value=Find></form>");
    press(OS_KEY_ENTER);
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    stage_type("dwa słowa");
    press(OS_KEY_TAB);
    CHECK_EQ(*mind->target, SELECT);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, PICK_VIEW);
    press(OS_KEY_DOWN);
    CHECK(stage_picture("choice"));
    press(OS_KEY_ENTER);
    CHECK(strstr(mind->row[1].text, "Titles"));
    press(OS_KEY_TAB);
    stage_http_text(200, "text/html", "<p>Found</p>");
    press(OS_KEY_ENTER);
    CHECK(!strcmp(sent(), "https://site.example/find?q=dwa+s%C5%82owa&in=t"));
    CHECK_EQ(stage_http_sent(NULL)->length, 0);
    /* To another host only after a question, which names it. */
    go_to("site.example/2",
          "<form action=https://find.other.example/><input name=q value=x></form>");
    press(OS_KEY_TAB);
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, ASK_VIEW);
    CHECK(strcmp(sent(), "https://find.other.example/?q=x"));
    stage_http_text(200, "text/html", "<p>Other</p>");
    press(OS_KEY_ENTER);
    CHECK(!strcmp(sent(), "https://find.other.example/?q=x"));
    CHECK_EQ(mind->mode, READ_VIEW);
    /* A password is never part of an address. */
    go_to("site.example/3", "<form><input type=password name=p><button>Go</button></form>");
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    stage_type("Tajne7");
    press(OS_KEY_ENTER);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, NOTICE_VIEW);
    CHECK(!strcmp(mind->notice, T(FORM_SECRET)));
    CHECK(!strcmp(sent(), "https://site.example/3"));
    press(OS_KEY_ESC);
    /* A longer text keeps its lines, and a choice of several. */
    go_to("site.example/4",
          "<form method=post><textarea name=t placeholder=Comment></textarea><select name=m "
          "multiple><option>A<option>B"
          "<option>C</select><input type=radio name=r value=1 checked> One <input type=radio "
          "name=r value=2> Two "
          "<button>Add</button></form>");
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    stage_type("raz\ndwa");
    CHECK(stage_picture("comment"));
    press(OS_KEY_ESC);
    CHECK_EQ(mind->mode, READ_VIEW);
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    press(OS_KEY_ENTER);
    press(OS_KEY_DOWN);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    press(OS_KEY_ESC);
    CHECK(strstr(mind->row[1].text, "A, C"));
    press(OS_KEY_TAB);
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    press(OS_KEY_TAB);
    stage_http_text(200, "text/html", "<p>Added</p>");
    press(OS_KEY_ENTER);
    static const char want[] = "t=raz%0D%0Adwa&m=A&m=C&r=2";
    const os_http_t *r = stage_http_sent(NULL);
    CHECK(r->length == sizeof want - 1 && !memcmp(r->body, want, r->length));
}

static void keeping(void)
{
    fresh();
    stage_type("www.site.example/");
    stage_http_cookies("sid=abc; Path=/; HttpOnly\nb=2; Path=/\n");
    stage_http_text(200, "text/html", "<p>One</p>");
    press(OS_KEY_ENTER);
    press('k');
    CHECK_EQ(mind->mode, COOKIE_VIEW);
    press(OS_KEY_ESC);
    CHECK_EQ(mind->mode, READ_VIEW);
    /* They go with the browser. */
    stage_close();
    begin();
    CHECK_EQ(mind->jar.used, 0);
    stage_type("www.site.example/");
    stage_http_cookies("sid=abc; Path=/; HttpOnly\nb=2; Path=/\n");
    stage_http_text(200, "text/html", "<p>One</p>");
    press(OS_KEY_ENTER);
    /* Unless the reader keeps those of the site. */
    press('k');
    press(OS_KEY_ENTER);
    CHECK(stage_picture("cookies"));
    press(OS_KEY_ESC);
    go_to("other.example", "<p>Two</p>");
    stage_close();
    begin();
    stage_type("site.example/");
    stage_http_text(200, "text/html", "<p>One</p>");
    press(OS_KEY_ENTER);
    CHECK_EQ(stage_http_sent(NULL)->headers[0], 0);
    go_to("www.site.example/", "<p>One</p>");
    CHECK(!strcmp(stage_http_sent(NULL)->headers, "Cookie: sid=abc; b=2\r\n"));
    /* From the start screen everything goes at once, also from the device. */
    press('n');
    stage_press('k', OS_CTRL);
    stage_wait(100);
    CHECK_EQ(mind->mode, COOKIE_VIEW);
    CHECK_EQ(mind->work.form.chosen, FORGET_ALL);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->jar.used, 0);
    CHECK_EQ(os_load("cookies", (char[1]){0}, 1), 0);
    press(OS_KEY_ESC);
    CHECK_EQ(mind->mode, HOME_VIEW);
    stage_close();
    begin();
    CHECK_EQ(mind->jar.used, 0);
    /* When nothing can be saved the reader hears of it. */
    stage_type("www.site.example/");
    stage_http_cookies("sid=abc; Path=/\n");
    stage_http_text(200, "text/html", "<p>One</p>");
    press(OS_KEY_ENTER);
    stage_values_full(true);
    press('k');
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, NOTICE_VIEW);
    CHECK(!strcmp(mind->notice, T(KEEP_FAIL)));
    press(OS_KEY_ESC);
    CHECK(!jar_keeps(&mind->jar, site_of(host_of("https://www.site.example/"))));
    stage_values_full(false);
}

/* ---- Anything at all ---- */

static unsigned luck = 7;
static unsigned chance(unsigned n)
{
    luck = luck * 1664525 + 1013904223;
    return (luck >> 8) % n;
}

/* Random pieces of what matters, among random bytes. */
static size_t noise(char *out, size_t room, const char *const *part, unsigned parts)
{
    size_t n = 0;
    for (unsigned i = chance(40); i && n + 64 < room; i--) {
        if (chance(5)) {
            const char *s = part[chance(parts)];
            size_t size = strlen(s);
            memcpy(out + n, s, size);
            n += size;
        } else
            for (unsigned k = chance(chance(20) ? 4 : 60); k; k--)
                out[n++] = (char)chance(256);
    }
    out[n] = 0;
    return n;
}

/* FUZZ=1000000 in the environment goes on for longer. */
static int rounds_wanted(int usual)
{
    const char *more = getenv("FUZZ");
    return more ? atoi(more) : usual;
}

static void anything(void)
{
    static const char *const bits[] = {"a=",
                                       "=",
                                       "; ",
                                       ";",
                                       "Path=/",
                                       "path=",
                                       "Domain=",
                                       ".site.example",
                                       "site.example",
                                       "co.uk",
                                       "Max-Age=",
                                       "-1",
                                       "99999999999999999999",
                                       "Expires=",
                                       "Thu, 01 Jan 2027",
                                       " 10:00:00",
                                       "Secure",
                                       "HttpOnly",
                                       "SameSite=None",
                                       "__Host-",
                                       "__Secure-",
                                       "\n",
                                       "\r\n",
                                       "sid"};
    static const char *const tags[] = {
        "<form ",    "action=",  "method=post", ">",          "<input ",      "type=",
        "hidden",    "password", "radio",       "checkbox",   "name=",        "value=",
        "a",         "'",        "\"",          "<select ",   "<option ",     "selected",
        "</select>", "<button ", "</button>",   "<textarea ", "</textarea",   "</form>",
        "&amp;",     "&#",       ";",           "<script>",   "</script>",    "<!--",
        "-->",       " ",        "multiple",    "<p>",        "<a href=x>",   "checked",
        "submit",    "image",    "=",           "x1f",        "placeholder=", "https://b.example/",
        "\x1f",      "\xc5",     "ż",           "readonly",   "disabled",     "<svg"};
    static char text[9000];
    int rounds = rounds_wanted(4000);
    jar = (jar_t){0};
    for (int i = 0; i < rounds; i++) {
        size_t n = noise(text, 1500, bits, sizeof bits / sizeof *bits);
        jar_answer(&jar, chance(2) ? "https://www.site.example/a/b?c" : "https://x.co.uk", text, n);
        const char *line = goes("https://www.site.example/a/b", chance(2), chance(2));
        for (const char *p = line; *p; p++)
            CHECK((unsigned char)*p >= ' ' && *p != 127);
        CHECK(jar.used <= JAR_SIZE && strlen(line) < COOKIE_LINE);
        if (!chance(50))
            jar_keep(&jar, site_of(host_of("https://www.site.example/")), chance(2));
        if (!chance(200))
            jar = (jar_t){0};
        char saved[JAR_SAVED];
        size_t kept = jar_pack(&jar, saved);
        static jar_t again;
        CHECK(!kept || jar_unpack(&again, saved, kept));
        n = noise(saved, sizeof saved, bits, sizeof bits / sizeof *bits);
        saved[0] = 1;
        jar_unpack(&again, saved, n);
    }
    for (int i = 0; i < rounds; i++) {
        size_t n = 0;
        for (unsigned k = chance(6) + 1; k; k--)
            n += noise(text + n, 1400, tags, sizeof tags / sizeof *tags);
        for (char *p = text; p < text + n; p++)
            *p = *p ? *p : ' ';
        text[n] = 0;
        CHECK(read_forms(text, chance(3) ? chance(300) + 1 : n + 1));
        CHECK(reader.saved <= LINK_SPACE);
        typed = (typed_t){0};
        int why;
        for (int k = 0; k < 3 && *found(BUTTON, k) == BUTTON; k++) {
            typed_set(&typed, LINE, (uint16_t)chance(400), "x\n&");
            const char *p = sends(k, chance(2), &why);
            CHECK_EQ(
                strspn(p, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789*-._+%&="),
                strlen(p));
        }
        for (const char *r = reader.links; r < reader.links + reader.saved; r += strlen(r) + 1)
            CHECK((*r == 'h' && starts(r, "https://")) ||
                  (is_record(r) && strlen(r) >= RECORD_HEAD &&
                   strlen(r) < (*r == SILENT ? RECORD_MOST : ADDRESS)));
    }
    release(&read_page.file);
}

/* Nothing on these screens is cut in any language. */
static void words_fit(void)
{
    static const struct {
        text_t id;
        os_font_t font;
        int room;
    } place[] = {{TEXT_SEND, Small, BUTTON_WIDE - 18}, {TEXT_ASK_HOST, Small, 220},
                 {TEXT_ASK_AGAIN, Small, 220},         {TEXT_ASK_KEYS, Caption, 220},
                 {TEXT_EDIT_KEYS, Caption, 110},       {TEXT_AREA_KEYS, Caption, 110},
                 {TEXT_SHOW_KEY, Caption, 104},        {TEXT_COOKIES, Medium, 120},
                 {TEXT_COOKIE_KEY, Caption, 110},      {TEXT_KEEP_SITE, Small, 180},
                 {TEXT_FORGET_SITE, Small, 180},       {TEXT_FORGET_ALL, Small, 180}};
    static const text_t titles[] = {TEXT_NO_FORM,     TEXT_FORM_FILES, TEXT_FORM_LONG,
                                    TEXT_FORM_SECRET, TEXT_FORM_LOST,  TEXT_KEEP_FAIL,
                                    TEXT_RUNNING,     TEXT_NO_SCRIPTS};
    for (int l = 0; l < TEXT_LANGUAGES; l++) {
        for (unsigned i = 0; i < sizeof place / sizeof *place; i++) {
            const char *t = text_in(text_codes[l], place[i].id);
            if (width(t, place[i].font) > place[i].room)
                printf("%s is %d px, want %d\n", t, width(t, place[i].font), place[i].room);
            CHECK(width(t, place[i].font) <= place[i].room);
        }
        for (unsigned i = 0; i < sizeof titles / sizeof *titles; i++) {
            const char *t = text_in(text_codes[l], titles[i]);
            int lines = 0;
            for (; *t; lines++)
                for (t += line_bytes(t, Medium, 220); *t == ' ';)
                    t++;
            CHECK(lines <= 3);
        }
    }
}

static void forms(void)
{
    words_fit();
    fresh();
    owners();
    dates();
    cookie_rules();
    cookie_limits();
    controls();
    odd_forms();
    anything();
    sign_in();
    posted();
    searches();
    keeping();
    release(&read_page.file);
}
