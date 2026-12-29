/* The app is compiled into this test a second time, so that the test can look at its memory. */
#define app_search app_seen
#include "app.c"
#undef app_search

#include "stage/stage.h"
#include "test.h"

static search_t *mind; /* The memory of the open app. */

static void spy_open(void *app, int64_t now)
{
    mind = app;
    app_seen.open(app, now);
}
static void begin(void)
{
    static os_app_t spy;
    spy = app_seen;
    spy.open = spy_open;
    stage_open(&spy);
}
static void fresh(const char *language, bool waits)
{
    stage_close();
    stage_forget();
    stage_language(language);
    stage_services(waits);
    begin();
    stage_wait(100);
}
static void restart(void)
{
    stage_close();
    begin();
}
static const char *sent(void)
{
    const os_http_t *r = stage_http_sent(NULL);
    return r ? r->url : "";
}
static void reply(int status, const char *text)
{
    stage_http_text(status, "application/json", text);
}
static uint16_t screen[240 * 136];
static void look(void)
{
    memcpy(screen, stage_pixels(), sizeof screen);
}
static bool same(void)
{
    return !memcmp(screen, stage_pixels(), 240 * 135 * 2);
}
static uint16_t pixel(int x, int y)
{
    return stage_pixels()[240 * y + x];
}
/* Without the scroll bar and the way the light comes in at the left. */
static bool same_rows(int y, int end)
{
    for (; y < end; y++)
        if (memcmp(screen + 240 * y, stage_pixels() + 240 * y, 236 * 2))
            return false;
    return true;
}

/* ---- Answers. All of them are written for this test. ---- */

static char body[70000];
static size_t body_size;

static void add(const char *s)
{
    size_t n = strlen(s);
    if (body_size + n >= sizeof body)
        abort();
    memcpy(body + body_size, s, n + 1);
    body_size += n;
}
static void add_row(const char *url, const char *title, const char *about)
{
    add(body_size ? ",{\"url\":\"" : "[{\"url\":\"");
    add(url);
    add("\",\"title\":[{\"value\":\"");
    add(title);
    add("\",\"is_bold\":false}],\"extract\":[{\"value\":\"");
    add(about);
    add("\",\"is_bold\":false}],\"source\":\"mwmbl\"}");
}
/* `n` results, then the end of the list. */
static const char *numbered(int n)
{
    body_size = 0;
    for (int i = 0; i < n; i++) {
        char url[64], title[32];
        snprintf(url, sizeof url, "https://www.strona%d.example/a", i);
        snprintf(title, sizeof title, "Wynik %d", i);
        add_row(url, title, "Opis.");
    }
    add(n ? "]" : "[]");
    return body;
}
static const char *page(const char *title, const char *extract)
{
    static char text[4096];
    snprintf(text, sizeof text,
             "{\"batchcomplete\":true,\"query\":{\"normalized\":[{\"fromencoded\":false,"
             "\"from\":\"x\",\"to\":\"y\"}],\"pages\":[{\"pageid\":7,\"ns\":0,\"title\":\"%s\","
             "\"extract\":\"%s\"}]}}",
             title, extract);
    return text;
}
static const char missing[] =
    "{\"query\":{\"pages\":[{\"ns\":0,\"title\":\"Brak\",\"missing\":true}]}}";

/* ---- Reading ---- */

static search_t parsed, other;

static bool read_all(search_t *a, const source_t *from, const char *text, size_t n, size_t piece)
{
    memset(a, 0, sizeof *a);
    from->start(a);
    for (size_t i = 0; i < n; i += piece) {
        /* Behind each piece the sanitizer watches. */
        size_t k = n - i < piece ? n - i : piece;
        char *copy = malloc(k);
        memcpy(copy, text + i, k);
        from->feed(a, copy, k);
        free(copy);
    }
    return from->whole(a);
}
static bool list(const char *text)
{
    return read_all(&parsed, &mwmbl, text, strlen(text), 4096);
}
static bool article(const char *text)
{
    return read_all(&parsed, &wikipedia, text, strlen(text), 4096) && parsed.found;
}
static bool same_answer(void)
{
    if (parsed.count != other.count || parsed.found != other.found ||
        strcmp(parsed.summary.title, other.summary.title) ||
        strcmp(parsed.summary.about, other.summary.about) ||
        strcmp(parsed.summary.url, other.summary.url))
        return false;
    for (int i = 0; i < parsed.count; i++) {
        const hit_t *x = &parsed.hits[i], *y = &other.hits[i];
        if (strcmp(x->url, y->url) || strcmp(x->title, y->title) || strcmp(x->about, y->about) ||
            x->cut != y->cut)
            return false;
    }
    return true;
}
/* Every place where the answer can be cut in two, every place where it can end too early, and
 * every byte alone. */
static void cut_everywhere(const source_t *from, const char *text)
{
    size_t n = strlen(text);
    CHECK(read_all(&parsed, from, text, n, n));
    CHECK(read_all(&other, from, text, n, 1) && same_answer());
    for (size_t at = 0; at < n; at++) {
        memset(&other, 0, sizeof other);
        from->start(&other);
        from->feed(&other, text, at);
        bool early = from->whole(&other);
        from->feed(&other, text + at, n - at);
        CHECK(!early && from->whole(&other) && same_answer());
        if (test_failures)
            return;
    }
}

static const char hard[] =
    "[ {\"source\":\"x\",\"extract\":[{\"is_bold\":true,\"value\":\"W \\\"nawiasach\\\" [a] {b} "
    "\"},{\"value\":\"i \\u017c\\u00F3\\u0142w \\ud83d\\ude00, \\ud83d sam \\ude00. \\ud835\\udc00\\n\\tDalej\"}],"
    "\"title\":[{\"value\":{\"value\":\"Nie\"}},{\"value\":\"Żółw \"},[\"Nie\"],{\"value\":\"błotny\",\"is_bold\":true},{\"value\":\" – "
    "opis\"}],\"url\":\"http://WWW.Zolw.Example:8080/a?b=[c]&d={e}#f\"},\r\n"
    "{\"score\":-1.5e+3,\"more\":{\"url\":\"https://wrong.example\",\"title\":[{\"value\":"
    "\"Nie\"}],\"list\":[[],{},[1,2,[true,false,null]],\"]}\"]},\"url\":\"https://drugi.example\","
    "\"title\":[],\"extract\":[]},"
    "{\"url\":null,\"title\":[{\"value\":\"Bez adresu\"}]},"
    "{\"title\":[{\"value\":\"Obcy adres\"}],\"url\":\"ftp://trzeci.example/\"},"
    "{\"url\":\"https:///pusty\"},"
    "{\"url\":\"HTTPS://Czwarty.Example./x y\"} ]";

static void reading(void)
{
    cut_everywhere(&mwmbl, hard);
    CHECK_EQ(parsed.count, 3);
    char domain[96];
    const hit_t *h = parsed.hits;
    CHECK(!strcmp(h[0].title, "Żółw błotny – opis"));
    CHECK(!strcmp(h[0].about, "W \"nawiasach\" [a] {b} i żółw …, … sam …. A Dalej"));
    CHECK(!strcmp(h[0].url, "http://WWW.Zolw.Example:8080/a?b=[c]&d={e}#f"));
    CHECK(domain_of(domain, sizeof domain, h[0].url) && !strcmp(domain, "zolw.example"));
    /* No title, and what lies deeper is not taken for one. */
    CHECK(!h[1].title[0] && !h[1].about[0]);
    CHECK(!strcmp(h[1].url, "https://drugi.example"));
    CHECK(domain_of(domain, sizeof domain, h[2].url) && !strcmp(domain, "czwarty.example"));
    CHECK(!strcmp(h[2].url, "HTTPS://Czwarty.Example./x%20y"));

    CHECK(list("[]") && !parsed.count);
    CHECK(list(" [ ] \n") && !parsed.count);
    static const char *const broken[] = {
        "", " ", "[", "[{", "<html>", "{}", "{\"detail\":\"x\"}", "\"[]\"", "[]]", "[] []", "[1,]",
        "[{\"url\":}]", "[{\"url\" \"x\"}]", "[{\"a\":1,}]", "[}", "[{]", "[nul]", "[1x]", "[\"\\x\"]",
        "[\"\\u12g4\"]", "[,]", "[{1:2}]", "[1 2]", "null", "[+]",
    };
    for (size_t i = 0; i < sizeof broken / sizeof *broken; i++) {
        bool whole = list(broken[i]);
        if (whole)
            printf("taken as whole: %s\n", broken[i]);
        CHECK(!whole && !parsed.count);
    }
    /* Deep, and deeper than the app follows. */
    char deep[200];
    for (int depth = DEPTH; depth <= DEPTH + 1; depth++) {
        memset(deep, '[', (size_t)depth);
        memset(deep + depth, ']', (size_t)depth);
        deep[2 * depth] = 0;
        CHECK(list(deep) == (depth == DEPTH));
    }
}

/* One result with the address as it stands in JSON. */
static bool taken(const char *url)
{
    body_size = 0;
    add_row(url, "Tytu\\u0142", "Opis.");
    add("]");
    CHECK(list(body));
    return parsed.count == 1;
}
/* What stands as the domain is the host that the code opens, or there is no result. */
static void hosts(void)
{
    char domain[96], cut[100];
    static const char *const good[][2] = {
        {"https://www.pl", "www.pl"},
        {"https://www.com/", "www.com"},
        {"https://www.example.example:443", "example.example"},
        {"https://a.example/@b.example", "a.example"},
        {"https://c.example?x@y", "c.example"},
        {"https://c.example#\\\\", "c.example"},
        {"https://xn--ggle-55da.com/", "xn--ggle-55da.com"},
        {"https://żółw-1.example", "żółw-1.example"},
        {"https://пример.рф/", "пример.рф"},
        {"https://shop.пример.рф/", "shop.пример.рф"},
    };
    for (size_t i = 0; i < sizeof good / sizeof *good; i++) {
        CHECK(taken(good[i][0]) && domain_of(domain, sizeof domain, parsed.hits[0].url));
        if (strcmp(domain, good[i][1]))
            printf("%s gives %s\n", good[i][0], domain);
        CHECK(!strcmp(domain, good[i][1]));
    }
    static const char *const bad[] = {
        "", "http", "http:/a.example", "httpx://a", "https://", "javascript:a", "//a.example",
        "https://:80", "https://.", "https://.a.example", "https://a..example",
        /* Characters that would be shown in another way, or not at all. */
        "https://g\\u1ecdogle.com/", "https://google\\u0301.com/", "https://goog\\u2113e.com/",
        "https://google.com\\u2215login.evil.example/", "https://\\u200b/", "https://a\\u00adb.example",
        "https://\\uff47oogle.com", "https://\\u017facebook.com", "https://a\\ud800.example",
        /* No letters, digits, - or . */
        "https://google%2ecom%2f.evil.example/", "https://a_b.example", "https://a!b.example",
        "https://[2001:db8::1]:80/", "https://a.example:x/", "https://a.example:123456/",
        "https://a.example:80:90/",
        /* Cyrillic that looks Latin: in a label, and as a whole one. */
        "https://g\\u043e\\u043egle.com/", "https://\\u0430\\u0440\\u0440\\u04cf\\u0435.com/",
        "https://\\u0441\\u043e\\u0441\\u0430.com/", "https://a.\\u0441\\u043e\\u0441\\u0430.com/",
        "https://g\\u043e\\u043egle.\\u0440\\u0444/", "https://a.\\u0440f/",
        /* A user, a backslash, a space and controls before the path. */
        "https://user:pass@a.example/", "https://google.com@evil.example/", "https://@a.example",
        "https://a.example\\\\@b.example/", "https://a.example\\\\b", "https://a.exa mple/",
        "https://a.exam\\tple/", "https://a.example\\n/", "https://\\u0000a.example/",
        "https://a.example\\u007f/",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        bool got = taken(bad[i]);
        if (got)
            printf("taken: %s\n", bad[i]);
        CHECK(!got);
    }

    /* The end of a long host stays, in the buffer and in the room on the screen. */
    CHECK(taken("https://accounts.google.com.session-7f3a.evil.example/login"));
    domain_of(domain, sizeof domain, parsed.hits[0].url);
    CHECK(!strcmp(domain, "accounts.google.com.session-7f3a.evil.example"));
    const char *shown = host_in(cut, domain, CaptionB, 135);
    CHECK(strstr(shown, "…") == shown && strstr(shown, ".evil.example"));
    CHECK(!strstr(shown, "google") && width(shown, CaptionB) <= 135);
    CHECK(host_in(cut, "a.example", CaptionB, 135)[0] == 'a');
    char url[600] = "https://google.com.";
    for (int i = 0; i < 10; i++)
        strcat(url, "żaaaaaaaaa");
    strcat(url, ".evil.example/");
    for (int i = 0; i < 2; i++, memmove(url + 8, url + 9, strlen(url + 8))) {
        CHECK(taken(url) && domain_of(domain, sizeof domain, parsed.hits[0].url));
        size_t n = strlen(domain);
        CHECK(n >= 90 && n < 96 && valid_utf8(domain, n) && strstr(domain, "…") == domain);
        CHECK(!strcmp(domain + n - 13, ".evil.example"));
    }

    /* Cut before the host ends, and just behind it. */
    for (int n = ADDRESS - 2; n <= ADDRESS; n++) {
        strcpy(url, "https://");
        while ((int)strlen(url) < n)
            strcat(url, (int)strlen(url) % 9 ? "a" : ".");
        strcat(url, ".evil.example/");
        CHECK(!taken(url));
        url[n] = 0;
        url[n - 1] = 'a';
        strcat(url, "/path");
        CHECK(taken(url) == (n < ADDRESS - 1));
    }
    strcpy(url, "https://google.com:");
    while (strlen(url) < 390)
        strcat(url, "a");
    strcat(url, "@evil.example/");
    CHECK(!taken(url));
}

static const char *cleaned(const char *in)
{
    static char out[64];
    cleaner_t f;
    clean_start(&f, out, sizeof out);
    for (const char *end = in + strlen(in); in < end;)
        clean(&f, gfx_utf8(&in, end));
    clean_end(&f);
    return out;
}
static void cleaning(void)
{
    static const char *const texts[][2] = {
        {"  a \t\n b\u00a0\u2003c  ", "a b c"},
        {"if a<b then swap them", "if a<b then swap them"},
        {"i<p it holds that", "i<p it holds that"},
        {"vector<int> <b> &lt; AT&T", "vector<int> <b> &lt; AT&T"},
        {"漢字 漢字", ""},
        {"漢字 x 漢", "… x …"},
        {"\u200b\u00ada\u0301b", "ab"},
        {"\x01", ""},
    };
    for (size_t i = 0; i < sizeof texts / sizeof *texts; i++) {
        const char *got = cleaned(texts[i][0]);
        if (strcmp(got, texts[i][1]))
            printf("%s\n  gives %s\n  not   %s\n", texts[i][0], got, texts[i][1]);
        CHECK(!strcmp(got, texts[i][1]));
    }
    /* UTF-8 that is none: a lone byte, a cut one, too long a form, half of a pair, too high. */
    static const char *const invalid[] = {"\x80", "\xc5", "\xc0\xaf", "\xe0\x80\xaf", "\xed\xa0\x80",
                                          "\xf4\x90\x80\x80", "\xff", "\xf0\x9f\x98"};
    for (size_t i = 0; i < sizeof invalid / sizeof *invalid; i++) {
        body_size = 0;
        char title[16];
        snprintf(title, sizeof title, "a%sb", invalid[i]);
        add_row("https://a.example", title, "x");
        add("]");
        CHECK(list(body) && parsed.count == 1 && !strcmp(parsed.hits[0].title, "a…b"));
    }
}

/* What a site shows to a program that it does not let in is no result, and takes no place. */
static void blocked(void)
{
    static const char *const away[] = {
        "Attention Required! | Cloudflare", "Just a moment...", "Just a moment\u2026", "Access Denied",
        "Access to this page has been denied.", "403 Forbidden", " 403  forbidden ",
    };
    static const char *const stay[] = {
        "403 Forbidden - what it means", "Access denied: a film", "Just a moment", "Cloudflare", "403", "",
        "Error 403 Forbidden",
    };
    enum { AWAY = sizeof away / sizeof *away, STAY = sizeof stay / sizeof *stay };
    body_size = 0;
    for (int i = 0; i < HITS; i++)
        add_row("https://away.example", away[i % AWAY], "Sorry, you have been blocked");
    for (int i = 0; i < STAY; i++)
        add_row("https://stay.example", stay[i], "x");
    add("]");
    cut_everywhere(&mwmbl, body);
    CHECK_EQ(parsed.count, STAY);
    for (int i = 0; i < STAY; i++)
        CHECK(!strcmp(parsed.hits[i].title, stay[i]) && !strcmp(parsed.hits[i].url, "https://stay.example"));
    /* The title may come after the rest. */
    CHECK(list("[{\"url\":\"https://a.example\",\"extract\":[],\"title\":[{\"value\":\"403 \"},"
               "{\"value\":\"Forbidden\"}]}]") && !parsed.count);
}

static void long_ones(void)
{
    static char text[1200];
    /* Two bytes for each letter, with either parity in front. */
    for (int odd = 0; odd < 2; odd++) {
        strcpy(text, odd ? "x" : "");
        for (int i = 0; i < 500; i++)
            strcat(text, "ł");
        body_size = 0;
        add_row("https://a.example", text, text);
        add("]");
        CHECK(list(body));
        const hit_t *h = parsed.hits;
        CHECK(valid_utf8(h->title, strlen(h->title)) && valid_utf8(h->about, strlen(h->about)));
        CHECK(strlen(h->title) >= 92 && strlen(h->title) < 96);
        CHECK(strlen(h->about) >= 236 && strlen(h->about) < 240);
        CHECK(!strcmp(h->title + strlen(h->title) - 3, "…"));
    }
    /* The longest address that is whole, and one more. */
    for (int n = ADDRESS - 1; n <= ADDRESS; n++) {
        strcpy(text, "https://a.example/");
        memset(text + 18, 'x', (size_t)n - 18);
        text[n] = 0;
        body_size = 0;
        add_row(text, "a", "b");
        add_row("https://b.example", "a", "b");
        add("]");
        CHECK(list(body) && parsed.count == 2);
        CHECK(parsed.hits[0].cut == (n == ADDRESS) && !parsed.hits[1].cut);
        CHECK_EQ(strlen(parsed.hits[0].url), ADDRESS - 1);
        CHECK(n == ADDRESS || encode(&parsed.qr, parsed.hits[0].url));
    }
    /* 60 KB: the first ten, whatever the size of the pieces. */
    body_size = 0;
    for (int i = 0; body_size < 60000; i++) {
        char url[64], title[64];
        snprintf(url, sizeof url, "https://nr%d.example/", i);
        snprintf(title, sizeof title, "Numer %d", i);
        add_row(url, title, text);
    }
    add("]");
    static const size_t sizes[] = {1, 7, 536, 1460, 4096, 70000};
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        CHECK(read_all(&parsed, &mwmbl, body, body_size, sizes[i]));
        CHECK_EQ(parsed.count, HITS);
        CHECK(!strcmp(parsed.hits[9].title, "Numer 9"));
        CHECK(!strcmp(parsed.hits[9].url, "https://nr9.example/"));
    }
}

static void article_reading(void)
{
    stage_language("pl");
    cut_everywhere(&wikipedia, page("Żółw (zwierzę) 100%", "Gad \\u017c\\n\\n\\\"x\\\"."));
    CHECK(parsed.found);
    CHECK(!strcmp(parsed.summary.title, "Żółw (zwierzę) 100%"));
    CHECK(!strcmp(parsed.summary.about, "Gad ż \"x\"."));
    CHECK(!strcmp(parsed.summary.url, "https://pl.wikipedia.org/wiki/"
                                      "%C5%BB%C3%B3%C5%82w_%28zwierz%C4%99%29_100%25"));
    CHECK(article(page("Order", "In an order a<b means that a comes first. More.")));
    CHECK(!strcmp(parsed.summary.about, "In an order a<b means that a comes first. More."));
    CHECK(!article(missing));
    CHECK(!article(page("Pusty", "")));
    CHECK(!article(page("Pusty", " \\n")));
    CHECK(!article(page("", "Tekst")));
    CHECK(!article("{\"query\":{\"pages\":[{\"title\":\"A\",\"extract\":\"B\",\"pageprops\":"
                   "{\"disambiguation\":\"\"}}]}}"));
    CHECK(article("{\"query\":{\"pages\":[{\"pageprops\":{\"x\":\"disambiguation\"},\"extract\":"
                  "\"B\",\"title\":\"A\"}]}}"));
    CHECK(!article("{\"query\":{\"redirects\":[{\"title\":\"A\",\"extract\":\"B\"}]}}"));
    CHECK(!article("{\"error\":{\"title\":\"A\",\"extract\":\"B\"}}"));
    CHECK(!article("{\"title\":\"A\",\"extract\":\"B\"}"));
}

/* ---- Asking ---- */

static void addresses(void)
{
    char before[600];
    fresh("pl", true);
    strcpy(before, sent());
    stage_type("zegar & słońce");
    stage_wait(3000);
    CHECK(!strcmp(sent(), before)); /* Not before Enter. */
    stage_type("  \n");
    CHECK(!strcmp(sent(), "https://api.mwmbl.org/api/v1/search/?s=zegar%20%26%20s%C5%82o%C5%84ce"));
    CHECK(!strcmp(stage_http_sent(NULL)->headers, ""));
    CHECK(!strcmp(mind->asked, "zegar & słońce"));
    reply(200, numbered(2));
    stage_wait(100);
    CHECK(!strcmp(sent(),
                  "https://pl.wikipedia.org/w/api.php?action=query&format=json&formatversion=2"
                  "&redirects=1&prop=extracts%7Cpageprops&ppprop=disambiguation&exintro=1"
                  "&explaintext=1&exchars=400&titles=zegar%20%26%20s%C5%82o%C5%84ce"));
    const char *languages[] = {"es", "fr", "de", "it"};
    const char *hosts[] = {"https://es.wikipedia.org/", "https://fr.wikipedia.org/",
                           "https://de.wikipedia.org/", "https://en.wikipedia.org/"};
    for (int i = 0; i < 4; i++) {
        fresh(languages[i], true);
        stage_type("a\n");
        reply(200, numbered(1));
        stage_wait(100);
        CHECK(strstr(sent(), hosts[i]) == sent());
    }
    /* The longest question, all of it in letters that take six characters each. */
    fresh("ru", true);
    for (int i = 0; i < 60; i++)
        stage_type("ж");
    CHECK_EQ(strlen(mind->query), 94);
    stage_type("\n");
    CHECK(strstr(sent(), "https://api.mwmbl.org/") == sent());
    reply(200, numbered(0));
    stage_wait(100);
    CHECK(strstr(sent(), "https://ru.wikipedia.org/") == sent());
    CHECK(strlen(sent()) > 94 * 3 && !strcmp(sent() + strlen(sent()) - 6, "%D0%B6"));
    /* Nothing to ask, and a question that would be two titles. */
    fresh("pl", true);
    strcpy(before, sent());
    stage_type("  \n");
    CHECK(!strcmp(sent(), before) && mind->screen == FIELD);
    stage_type("a|b\n");
    reply(200, numbered(0));
    stage_wait(100);
    CHECK(strstr(sent(), "api.mwmbl.org") && mind->screen == NOTHING);
}

static void question_asked(const char *text)
{
    stage_type(text);
    stage_type("\n");
}
static void outcomes(void)
{
    static const struct {
        int status;
        const char *body;
        int error;
        screen_t screen;
    } cases[] = {
        {202, "<html>Later.</html>", 0, FAILED},
        {202, "", 0, FAILED},
        {400, "{}", 0, REFUSED},
        {403, "<html>", 0, REFUSED},
        {404, "", 0, REFUSED},
        {429, "", 0, REFUSED},
        {429, "[]", 0, REFUSED},
        {500, "", 0, FAILED},
        {503, "<html>", 0, FAILED},
        {200, "", 0, FAILED},
        {200, "<html>Log in</html>", 0, FAILED},
        {200, "[{\"url\":\"https://a.example\"", 0, FAILED},
        {200, "{\"detail\":\"x\"}", 0, FAILED},
        {0, NULL, OS_OFFLINE, OFFLINE},
        {0, NULL, OS_FAILED_REQUEST, FAILED},
        {0, NULL, OS_DENIED, FAILED},
        {0, NULL, OS_TOO_LARGE, FAILED},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        fresh("pl", true);
        question_asked("zegar");
        if (cases[i].error)
            stage_http(0, NULL, NULL, cases[i].error);
        else
            reply(cases[i].status, cases[i].body);
        stage_wait(100);
        CHECK_EQ(mind->screen, cases[i].screen);
        CHECK(strstr(sent(), "api.mwmbl.org") && !mind->from); /* Nobody else, and not again. */
        stage_wait(5000);
        CHECK_EQ(mind->screen, cases[i].screen);
        /* Enter asks again. */
        stage_press(OS_KEY_ENTER, 0);
        CHECK(mind->screen == WAITING && mind->from == &mwmbl);
        reply(200, numbered(3));
        stage_wait(100);
        CHECK(mind->screen == LIST && mind->count == 3);
    }
    /* The owner has not agreed to the hosts. */
    fresh("pl", true);
    stage_agrees(false);
    question_asked("zegar");
    CHECK_EQ(mind->screen, FAILED);
    stage_agrees(true);

    /* No results, and what Wikipedia then has or has not. */
    static const struct {
        int status;
        const char *body;
        screen_t screen;
    } then[] = {{200, missing, NOTHING}, {500, "", NOTHING}, {200, "{\"query\":", NOTHING}, {200, NULL, LIST}};
    for (size_t i = 0; i < sizeof then / sizeof *then; i++) {
        fresh("pl", true);
        question_asked("zegar");
        reply(200, i & 1 ? "[{\"url\":\"ftp://a.example\"}]"
                         : "[{\"url\":\"https://google.com@evil.example/\"},"
                           "{\"url\":\"https://g\\u1ecdogle.com/\"}]");
        stage_wait(100);
        CHECK(mind->screen == WAITING && mind->from == &wikipedia);
        reply(then[i].status, then[i].body ? then[i].body : page("Zegar", "Tekst."));
        stage_wait(100);
        CHECK_EQ(mind->screen, then[i].screen);
    }
    CHECK(mind->at == -1 && mind->summarized && !mind->count);

    /* Results that came before the answer broke stay, and Wikipedia says nothing of its own. */
    fresh("pl", true);
    question_asked("zegar");
    numbered(2);
    body[body_size - 1] = 0;
    reply(200, body);
    stage_wait(100);
    CHECK(mind->screen == LIST && mind->count == 2 && mind->from == &wikipedia);
    look();
    stage_http(0, NULL, NULL, OS_FAILED_REQUEST);
    stage_wait(100);
    CHECK(mind->screen == LIST && !mind->from && same());
}

/* An answer of 17 KB, which takes the app two looks. */
static void slow_answer(int first)
{
    static char gap[17001];
    memset(gap, ' ', sizeof gap - 1);
    numbered(first);
    body[--body_size] = 0;
    add(gap);
    add_row("https://koniec.example/", "Koniec", "Opis.");
    add("]");
    reply(200, body);
}
static void on_the_way(void)
{
    /* Three complete results are enough to show the list, two are not. */
    for (int first = 2; first <= 3; first++) {
        fresh("pl", true);
        question_asked("zegar");
        slow_answer(first);
        stage_wait(30);
        CHECK(mind->from == &mwmbl && mind->count == first);
        CHECK_EQ(mind->screen, first == 3 ? LIST : WAITING);
        look();
        stage_http(0, NULL, NULL, OS_OFFLINE); /* Now the network goes. */
        stage_wait(100);
        CHECK(mind->screen == LIST && mind->count == first);
        CHECK(!mind->from && strstr(sent(), "api.mwmbl.org"));
    }
    /* An answer that is no list, or breaks, is not read to its end. */
    for (int i = 0; i < 3; i++) {
        fresh("pl", true);
        question_asked("zegar");
        body_size = 0;
        add(i == 0   ? "<html>"
            : i == 1 ? "{\"results\":{\"url\":\"https://a.example\"},\"x\":\""
                     : "[{\"url\":\"https://a.example\"},{\"url\":\"https://b.example\",\"x\":nul}");
        while (body_size < 17000)
            add(" garbage");
        reply(200, body);
        stage_wait(30);
        CHECK_EQ(mind->screen, i < 2 ? FAILED : LIST);
        CHECK(mind->from == (i < 2 ? NULL : &wikipedia) && mind->count == (i < 2 ? 0 : 1));
    }
    /* More rows are added below. */
    fresh("pl", true);
    question_asked("zegar");
    slow_answer(3);
    stage_wait(30);
    look();
    stage_wait(100);
    CHECK(mind->count == 4 && mind->at == 0 && mind->from == &wikipedia);
    CHECK(same_rows(25, 25 + 3 * 37 - 1));

    /* After the tenth the rest is not read. */
    fresh("pl", true);
    question_asked("zegar");
    numbered(12);
    reply(200, body);
    stage_wait(100);
    CHECK(mind->count == 10 && mind->from == &wikipedia);
    reply(200, page("Zegar", "Tekst."));
    stage_wait(100);
    CHECK(mind->summarized && mind->count == 10 && mind->at == -1);
    CHECK(!strcmp(mind->hits[9].title, "Wynik 9"));
}

static void stopping(void)
{
    /* Esc and a letter, in the first moment, in the light, and while Wikipedia is asked. */
    for (int stage = 0; stage < 3; stage++)
        for (int letter = 0; letter < 2; letter++) {
            fresh("pl", true);
            question_asked("zegar");
            if (stage == 2)
                reply(200, numbered(0));
            stage_wait(stage ? 1000 : 100);
            CHECK(mind->screen == WAITING && mind->from == (stage == 2 ? &wikipedia : &mwmbl));
            if (letter)
                stage_type("y");
            else
                stage_press(OS_KEY_ESC, 0);
            CHECK(mind->screen == FIELD && !mind->from && stage_typing());
            CHECK(!strcmp(mind->query, letter ? "zegary" : "zegar"));
            stage_wait(1000);
            CHECK(mind->screen == FIELD && !mind->count);
        }
    /* From the list, while Wikipedia is still asked. */
    fresh("pl", true);
    question_asked("zegar");
    reply(200, numbered(4));
    stage_wait(100);
    stage_press(OS_KEY_ESC, 0);
    CHECK(mind->screen == FIELD && !mind->from && !strcmp(mind->query, "zegar"));
    /* The next question does not show anything of this one. */
    stage_type(" 2\n");
    reply(200, page("Zegar", "Tekst.")); /* As if the old answer came now. */
    stage_wait(100);
    CHECK(mind->screen == FAILED && !mind->count && !mind->summarized);
    stage_type("3\n");
    CHECK(!strcmp(mind->asked, "zegar 23"));
    reply(200, "[]");
    stage_wait(100);
    reply(200, missing);
    stage_wait(100);
    CHECK_EQ(mind->screen, NOTHING);
    /* Closing in the middle. */
    question_asked("4");
    stage_close();

    /* Backspace in the list, and a letter. */
    fresh("pl", true);
    question_asked("zegar");
    reply(200, numbered(4));
    stage_wait(100);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(mind->screen == FIELD && !strcmp(mind->query, "zega"));
    stage_type("r\n");
    reply(200, numbered(4));
    stage_wait(100);
    CHECK(!stage_typing()); /* The arrows need no Fn. */
    stage_press(OS_KEY_TAB, 0);
    CHECK_EQ(mind->screen, LIST);
    stage_type("k");
    CHECK(mind->screen == FIELD && !strcmp(mind->query, "zegark") && stage_typing());
}

/* Nothing changes for 0.4 s, and then about 30 pictures a second. */
static void waiting(void)
{
    fresh("pl", true);
    stage_type("zegar");
    look();
    stage_type("\n");
    CHECK(same());
    stage_wait(350);
    CHECK(same());
    stage_wait(100);
    CHECK(!same());
    int pictures = 0;
    for (int i = 0; i < 100; i++) {
        look();
        stage_wait(10);
        pictures += !same();
    }
    CHECK(pictures >= 15 && pictures <= 31);
    /* Also over another screen. */
    fresh("pl", true);
    question_asked("zegar");
    reply(500, "");
    stage_wait(100);
    look();
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
    CHECK(same());
}

/* ---- The list ---- */

/* `downs` times down before the summary comes. */
static void late_summary(int results, int downs, int ups)
{
    fresh("pl", true);
    question_asked("zegar");
    reply(200, numbered(results));
    stage_wait(100);
    for (int i = 0; i < downs; i++)
        stage_press(OS_KEY_DOWN, 0);
    for (int i = 0; i < ups; i++)
        stage_press(OS_KEY_UP, 0);
    int at = mind->at, y = row_top(mind, at) - mind->scroll;
    look();
    reply(200, page("Zegar", "Tekst o zegarze."));
    stage_wait(100);
    CHECK(mind->summarized);
    if (!downs && !ups) {
        CHECK(mind->at == -1 && !mind->scroll);
        return;
    }
    CHECK_EQ(mind->at, at);
    CHECK_EQ(row_top(mind, at) - mind->scroll, y);
    CHECK(same_rows(0, 135));
    /* The bar says that there is something above, also when all the rows fit. */
    CHECK(pixel(237, 26) != rgb(FOG));
    bool bar = false;
    for (int i = 26; i < 135; i++)
        bar |= pixel(237, i) == rgb(FOG);
    CHECK(bar);
    /* The summary is above, and the first row below it. */
    for (int i = 0; i <= results; i++)
        stage_press(OS_KEY_UP, 0);
    CHECK(mind->at == -1 && !mind->scroll);
}
static void late_summaries(void)
{
    late_summary(4, 0, 0);
    late_summary(1, 1, 0); /* The only row, and less than a screen. */
    late_summary(3, 1, 0);
    late_summary(3, 2, 1);
    late_summary(10, 9, 0);
    late_summary(10, 9, 4);
    late_summary(10, 0, 1);

    /* While a result is open, and on the way back from it. */
    fresh("pl", true);
    question_asked("zegar");
    reply(200, numbered(8));
    stage_wait(100);
    for (int i = 0; i < 4; i++)
        stage_press(OS_KEY_DOWN, 0);
    static uint16_t rows[240 * 136], opened[240 * 136];
    memcpy(rows, stage_pixels(), sizeof rows);
    stage_press(OS_KEY_ENTER, 0);
    memcpy(opened, stage_pixels(), sizeof opened);
    reply(200, page("Zegar", "Tekst o zegarze."));
    stage_wait(100);
    CHECK(mind->summarized && !memcmp(opened, stage_pixels(), 240 * 135 * 2));
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->screen, CODE);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!memcmp(opened, stage_pixels(), 240 * 135 * 2));
    stage_press(OS_KEY_ESC, 0);
    CHECK(mind->screen == LIST && mind->at == 4);
    memcpy(screen, rows, sizeof screen);
    CHECK(same_rows(0, 135));
    /* Opened without a move before: the row stays too. */
    fresh("pl", true);
    question_asked("zegar");
    reply(200, numbered(8));
    stage_wait(100);
    look();
    stage_press(OS_KEY_ENTER, 0);
    reply(200, page("Zegar", "Tekst o zegarze."));
    stage_wait(100);
    stage_press(OS_KEY_ESC, 0);
    CHECK(mind->at == 0 && same_rows(0, 135));
}
static void moving(void)
{
    fresh("pl", true);
    question_asked("zegar");
    reply(200, numbered(10));
    stage_wait(100);
    reply(200, page("Zegar", "Tekst o zegarze."));
    stage_wait(100);
    /* The chosen row is always whole on the screen, and at the ends nothing happens. */
    for (int i = 0; i < 28; i++) {
        stage_press(i < 14 ? OS_KEY_DOWN : OS_KEY_UP, 0);
        int top = row_top(mind, mind->at) - mind->scroll;
        CHECK(top >= 0 && top + (mind->at < 0 ? SUMMARY : HIT_ROW) <= LIST_ROOM);
        CHECK_EQ(mind->at, i < 10 ? i : i < 14 ? 9 : 22 - i > -1 ? 22 - i : -1);
    }
    /* In Russian the keys of the arrows give letters, and are arrows all the same. */
    fresh("ru", true);
    question_asked("часы");
    reply(200, numbered(4));
    stage_wait(100);
    CHECK(stage_typing());
    stage_type(".");
    CHECK(mind->screen == LIST && mind->at == 1);
    stage_type("ж");
    CHECK(mind->screen == LIST && mind->at == 0);
    stage_type("к");
    CHECK(mind->screen == FIELD && !strcmp(mind->query, "часык"));
}

/* ---- One result ---- */

/* The part of the screen from `left` and above `bottom` has the code of `qr` and is white besides.
 * Around the code are four modules of white, or what the screen has left for the largest ones. */
static bool code_stands(int left, int cell, int bottom)
{
    const qr_t *q = &mind->qr;
    int size = q->size * cell, top = -1, x0 = -1;
    for (int y = 0; y < bottom && top < 0; y++)
        for (int x = left; x < 240 && top < 0; x++)
            if (!pixel(x, y)) {
                top = y;
                x0 = x;
            }
    int quiet = size + 8 * cell > bottom ? (bottom - size) / 2 : 4 * cell;
    if (top < quiet || top + size + quiet > bottom || x0 < left + 4 * cell ||
        x0 + size + 4 * cell > 240)
        return false;
    for (int y = 0; y < bottom; y++)
        for (int x = left; x < 240; x++) {
            int i = x < x0 ? -1 : (x - x0) / cell, j = y < top ? -1 : (y - top) / cell;
            bool dark = i >= 0 && j >= 0 && i < q->size && j < q->size && qr_dark(q, i, j);
            if (pixel(x, y) != (dark ? 0 : 0xffff))
                return false;
        }
    return true;
}
/* No panel: nothing is as white as one. */
static bool no_white(void)
{
    for (int i = 0; i < 240 * 135; i++)
        if (stage_pixels()[i] == 0xffff)
            return false;
    return true;
}
static void codes(void)
{
    char url[ADDRESS + 40] = "https://a.example/";
    /* From the smallest code to the largest, and one byte more. */
    static const int lengths[] = {18, 32, 53, 78, 106, 134, 154, 192, 230, 271, 321, 367, 368};
    for (size_t i = 0; i < sizeof lengths / sizeof *lengths; i++) {
        int n = lengths[i];
        for (int k = 18; k < n; k++)
            url[k] = (char)('a' + k * 7 % 26);
        url[n] = 0;
        body_size = 0;
        add_row(url, "Tytuł", "Opis strony.");
        add("]");
        fresh("pl", true);
        question_asked("zegar");
        reply(200, body);
        stage_wait(100);
        stage_press(OS_KEY_ENTER, 0);
        CHECK(!stage_typing());
        if (n == ADDRESS) {
            CHECK(!mind->coded && no_white());
            stage_press(OS_KEY_ENTER, 0);
            CHECK_EQ(mind->screen, HIT);
            continue;
        }
        CHECK(mind->coded);
        int size = mind->qr.size, large = 135 / (size + 8);
        /* Beside the text up to version 8, 192 bytes. */
        CHECK((panel(mind) > 0) == (n <= 192));
        CHECK(n <= 192 ? code_stands(240 - panel(mind), 2, 118) : no_white());
        look();
        stage_press(OS_KEY_ENTER, 0);
        CHECK_EQ(mind->screen, CODE);
        CHECK(code_stands(0, large < 2 ? 2 : large, 135));
        stage_press(OS_KEY_DOWN, 0);
        stage_type("x");
        CHECK_EQ(mind->screen, CODE);
        stage_press(OS_KEY_ESC, 0);
        CHECK(mind->screen == HIT && same());
        stage_press(OS_KEY_ESC, 0);
        CHECK_EQ(mind->screen, LIST);
    }
}
static void scrolling(void)
{
    fresh("pl", true);
    question_asked("zegar");
    body_size = 0;
    add_row("https://a.example/", "Tytuł", "Krótki opis.");
    add("]");
    reply(200, body);
    stage_wait(100);
    char text[900] = "Początek";
    for (int i = 0; i < 60; i++)
        strcat(text, " słowo dalej");
    reply(200, page("Zegar", text));
    stage_wait(100);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(mind->at == -1 && mind->coded);
    look();
    for (int i = 0; i < 60; i++)
        stage_press(OS_KEY_DOWN, 0);
    int end = mind->down;
    CHECK(end > 135 && !same());
    /* The last line is on the screen, and one step back moves at once. */
    CHECK_EQ(draw_text(&(gfx_surface_t){0}, mind) - end, 135);
    stage_press(OS_KEY_UP, 0);
    CHECK_EQ(mind->down, end - 30);
    for (int i = 0; i < 60; i++)
        stage_press(OS_KEY_UP, 0);
    CHECK(same());
    /* What fits does not move. */
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->at, 0);
    look();
    stage_press(OS_KEY_DOWN, 0);
    CHECK(same());
}

/* ---- The last questions ---- */

static void asked_before(void)
{
    char text[8];
    fresh("pl", true);
    stage_press(OS_KEY_DOWN, 0);
    CHECK_EQ(mind->at, -1); /* There are none. */
    for (int i = 0; i < 10; i++) {
        snprintf(text, sizeof text, "p%d", i);
        question_asked(text);
        stage_press(OS_KEY_ESC, 0);
        stage_press(OS_KEY_ESC, 0);
    }
    CHECK(mind->recents == 8 && !strcmp(mind->recent[0], "p9") && !strcmp(mind->recent[7], "p2"));
    question_asked("p5");
    CHECK(mind->recents == 8 && !strcmp(mind->recent[0], "p5") && !strcmp(mind->recent[1], "p9") &&
          !strcmp(mind->recent[4], "p6") && !strcmp(mind->recent[5], "p4"));
    restart();
    CHECK(mind->recents == 8 && !strcmp(mind->recent[0], "p5") && !strcmp(mind->recent[7], "p2"));
    /* Into them and out again. */
    stage_press(OS_KEY_DOWN, 0);
    CHECK_EQ(mind->at, 0);
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_UP, 0);
    CHECK_EQ(mind->at, -1);
    for (int i = 0; i < 12; i++)
        stage_press(OS_KEY_DOWN, 0);
    CHECK_EQ(mind->at, 7);
    /* Backspace takes one away, once for each press. */
    stage_hold(OS_KEY_BACKSPACE, 1000);
    CHECK(mind->recents == 7 && mind->at == 6);
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(mind->recents == 6 && mind->at == 5 && !strcmp(mind->recent[5], "p3"));
    /* Enter asks one again, and it moves to the top. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(strstr(sent(), "?s=p3") && !strcmp(mind->recent[0], "p3") && mind->recents == 6);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!strcmp(mind->query, "p3"));
    /* A letter goes to the field. */
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_type("x");
    CHECK(mind->at == -1 && !strcmp(mind->query, "x") && mind->recents == 6);
    stage_press(OS_KEY_DOWN, 0); /* They are not on the screen now. */
    CHECK_EQ(mind->at, -1);
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());

    /* All of the longest ones. */
    stage_forget();
    begin();
    for (int i = 0; i < 8; i++) {
        stage_type(i & 1 ? "a" : "b");
        for (int k = 0; k < 100; k++)
            stage_press((unsigned)('a' + i), 0);
        stage_press(OS_KEY_ENTER, 0);
        stage_press(OS_KEY_ESC, 0);
        stage_press(OS_KEY_ESC, 0);
    }
    restart();
    CHECK(mind->recents == 8 && strlen(mind->recent[0]) == 95 && strlen(mind->recent[7]) == 95);
    /* The last one goes, and none comes back. */
    stage_press(OS_KEY_DOWN, 0);
    for (int i = 0; i < 9; i++)
        stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(!mind->recents && mind->at == -1);
    restart();
    CHECK(!mind->recents);

    /* Storage that is full keeps the older ones, and the app its own until it closes. */
    question_asked("stare");
    stage_values_full(true);
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    question_asked("nowe");
    CHECK(mind->recents == 2 && !strcmp(mind->recent[0], "nowe"));
    restart();
    CHECK(mind->recents == 1 && !strcmp(mind->recent[0], "stare"));
    /* What is taken away does not come back, even so. */
    stage_values_full(false);
    question_asked("dalej");
    restart();
    CHECK_EQ(mind->recents, 2);
    stage_values_full(true);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(mind->recents == 1 && !strcmp(mind->recent[0], "stare"));
    restart();
    for (int i = 0; i < mind->recents; i++)
        CHECK(strcmp(mind->recent[i], "dalej"));
    stage_values_full(false);
}

/* ---- Pictures ---- */

typedef struct {
    const char *language, *question, *longer, *part, *recent[4];
    const char *rows[5][3];
    const char *title, *extract;
} sample_t;
static const sample_t samples[] = {
    {"pl", "zegar słoneczny", "jak zrobić zegar słoneczny z drewna", "/kolejna-czesc",
     {"sery z owczego mleka", "pogoda w tatrach", "m5stack cardputer adv", "rozkład jazdy kraków"},
     {{"https://www.ogrodowezegary.example/budowa", "Jak zbudować zegar słoneczny",
       "Tarcza, gnomon i ustawienie na północ krok po kroku, razem z tabelą poprawek dla polskich "
       "miast."},
      {"https://szlakizegarow.example/polska", "Najstarsze zegary słoneczne w Polsce",
       "Mapa zegarów na kościołach i ratuszach wraz z opisem tarcz."},
      {"https://sklep.example/zegary?rodzaj=ogrodowe", "Zegar słoneczny do ogrodu",
       "Mosiężne i kamienne modele."},
      {"https://astronomia.example/rownanie-czasu", "Równanie czasu",
       "Dlaczego cień spieszy się w listopadzie, a spóźnia w lutym."},
      {"https://muzeum-techniki-i-astronomii.example/", "Wystawa zegarów", "Do końca maja."}},
     "Zegar słoneczny",
     "Zegar słoneczny – przyrząd, który wskazuje porę dnia położeniem cienia rzucanego przez "
     "wskazówkę na tarczę z godzinami. Wskazówka jest zwykle równoległa do osi Ziemi. Tarcza może "
     "leżeć poziomo, wisieć na ścianie albo mieć kształt pierścienia."},
    {"en", "garden sundial", "how to build a sundial out of wood", "/another-part",
     {"sheep milk cheese", "weather in the mountains", "m5stack cardputer adv", "train timetable"},
     {{"https://www.gardensundials.example/build", "How to build a garden sundial",
       "The dial, the gnomon and how to point it north step by step, with a table of corrections "
       "for large cities."},
      {"https://sundialtrails.example/map", "The oldest sundials on churches and town halls",
       "A map with a description of each dial."},
      {"https://shop.example/sundials?kind=garden", "Sundials for the garden",
       "Models of brass and stone."},
      {"https://astronomy.example/equation-of-time", "The equation of time",
       "Why the shadow is early in November and late in February."},
      {"https://museum-of-technology-and-time.example/", "Exhibition of clocks", "Until May."}},
     "Sundial",
     "A sundial is a device that tells the time of day by the place of the shadow that a pointer "
     "throws on a dial with the hours. The pointer is usually parallel to the axis of the Earth. "
     "The dial can lie flat, hang on a wall or have the shape of a ring."},
    {"ru", "солнечные часы", "как сделать солнечные часы из дерева", "/chast",
     {"овечий сыр", "погода в горах", "m5stack cardputer adv", "расписание поездов"},
     {{"https://www.sadovye-chasy.example/sdelat", "Как построить солнечные часы своими руками",
       "Циферблат, гномон и установка на север шаг за шагом, с таблицей поправок для больших "
       "городов."},
      {"https://marshruty.example/chasy", "Старейшие солнечные часы на ратушах",
       "Карта и описание каждого циферблата."},
      {"https://magazin.example/chasy", "Солнечные часы для сада", "Модели из латуни и камня."},
      {"https://astronomiya.example/uravnenie", "Уравнение времени",
       "Почему тень спешит в ноябре и отстаёт в феврале."},
      {"https://muzey-tekhniki-i-vremeni.example/", "Выставка часов", "До конца мая."}},
     "Солнечные часы",
     "Солнечные часы – прибор, который показывает время дня по положению тени, падающей от "
     "стрелки на циферблат с часами. Стрелка обычно параллельна оси Земли. Циферблат может лежать "
     "горизонтально, висеть на стене или иметь форму кольца."},
};
/* In Polish every screen, in the other languages those with words of the app or a tight text. */
static void picture(const sample_t *m, const char *name)
{
    static const char once[] = " recent-chosen recent-last typing waiting waiting-lower "
                               "results-first results-end code code-largest no-code-end "
                               "long-host-row long-host ";
    char full[64];
    snprintf(full, sizeof full, " %s ", name);
    if (strcmp(m->language, "pl") && strstr(once, full))
        return;
    snprintf(full, sizeof full, "%s%s%s", name, strcmp(m->language, "pl") ? "-" : "",
             strcmp(m->language, "pl") ? m->language : "");
    CHECK(stage_picture(full));
}
static void sample_rows(const sample_t *m)
{
    body_size = 0;
    for (int i = 0; i < 5; i++)
        add_row(m->rows[i][0], m->rows[i][1], m->rows[i][2]);
    add("]");
}
static void pictures(const sample_t *m)
{
    fresh(m->language, true);
    picture(m, "start");
    for (int i = 0; i < 4; i++) {
        question_asked(m->recent[i]);
        stage_press(OS_KEY_ESC, 0);
        stage_press(OS_KEY_ESC, 0);
    }
    picture(m, "recent");
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_DOWN, 0);
    picture(m, "recent-chosen");
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_DOWN, 0);
    picture(m, "recent-last");
    stage_type(m->longer);
    picture(m, "typing");
    stage_press(OS_KEY_ESC, 0);
    question_asked(m->question);
    stage_wait(750);
    picture(m, "waiting");
    stage_wait(1000);
    picture(m, "waiting-lower");
    sample_rows(m);
    reply(200, body);
    stage_wait(100);
    picture(m, "results-first");
    reply(200, page(m->title, m->extract));
    stage_wait(100);
    picture(m, "results");
    stage_press(OS_KEY_ENTER, 0);
    picture(m, "summary");
    for (int i = 0; i < 20; i++)
        stage_press(OS_KEY_DOWN, 0);
    picture(m, "summary-end");
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_DOWN, 0);
    picture(m, "results-chosen");
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_ENTER, 0);
    picture(m, "result");
    stage_press(OS_KEY_ENTER, 0);
    picture(m, "code");
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    for (int i = 0; i < 6; i++)
        stage_press(OS_KEY_DOWN, 0);
    picture(m, "results-end");

    /* The longest address that a code holds, then a longer one. */
    char url[ADDRESS + 40];
    strcpy(url, m->rows[0][0]);
    while (strlen(url) < ADDRESS)
        strcat(url, m->part);
    char next = url[ADDRESS - 1];
    url[ADDRESS - 1] = 0;
    body_size = 0;
    add_row(url, m->rows[0][1], m->rows[0][2]);
    add("]");
    stage_press(OS_KEY_ESC, 0);
    stage_type("\n");
    reply(200, body);
    stage_wait(100);
    stage_press(OS_KEY_ENTER, 0);
    picture(m, "large-code-only");
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(mind->qr.version, QR_VERSION_MAX);
    picture(m, "code-largest");
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    url[ADDRESS - 1] = next;
    body_size = 0;
    add_row(url, m->rows[0][1], m->rows[0][2]);
    add("]");
    stage_press(OS_KEY_ESC, 0);
    stage_type("\n");
    reply(200, body);
    stage_wait(100);
    stage_press(OS_KEY_ENTER, 0);
    picture(m, "no-code");
    for (int i = 0; i < 20; i++)
        stage_press(OS_KEY_DOWN, 0);
    picture(m, "no-code-end");
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);

    /* Whose a host is stands at its end. */
    body_size = 0;
    add_row("https://accounts.google.com.session-7f3a.evil.example/login", m->rows[0][1],
            m->rows[0][2]);
    add_row("https://accounts.google.com.session-7f3a.evil.example/login", "", "");
    add("]");
    stage_type("\n");
    reply(200, body);
    stage_wait(100);
    picture(m, "long-host-row");
    stage_press(OS_KEY_ENTER, 0);
    picture(m, "long-host");
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);

    stage_type("\n");
    reply(200, "[]");
    stage_wait(100);
    reply(200, missing);
    stage_wait(100);
    picture(m, "nothing");
    stage_type("\n");
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(100);
    picture(m, "offline");
    stage_type("\n");
    reply(429, "");
    stage_wait(100);
    picture(m, "refused");
    stage_type("\n");
    reply(500, "");
    stage_wait(100);
    picture(m, "failed");
}

/* What stands on one line has room there in every language. */
static void words_fit(void)
{
    static const struct {
        int text;
        os_font_t font;
        int room;
    } all[] = {
        {TEXT_ASK, OS_FONT_17_BOLD, 184},     {TEXT_NOTHING, OS_FONT_17_BOLD, 166},
        {TEXT_OFFLINE, OS_FONT_17_BOLD, 166}, {TEXT_REFUSED, OS_FONT_17_BOLD, 166},
        {TEXT_FAILED, OS_FONT_17_BOLD, 166},  {TEXT_OTHER_WORDS, OS_FONT_14, 166},
        {TEXT_CHECK, OS_FONT_14, 166},        {TEXT_AGAIN, OS_FONT_14, 166},
        {TEXT_ENLARGE, OS_FONT_12, 80},       {TEXT_SHOW_CODE, OS_FONT_12, 80},
    };
    for (int l = 0; l < TEXT_LANGUAGES; l++) {
        char later[96];
        snprintf(later, sizeof later, "%s: %s", mwmbl.name,
                 text_in(text_codes[l], TEXT_LATER));
        CHECK(width(later, Small) <= 170);
        for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
            const char *t = text_in(text_codes[l], all[i].text);
            int w = width(t, all[i].font);
            if (w > all[i].room)
                printf("%s takes %d px of %d\n", t, w, all[i].room);
            CHECK(w <= all[i].room);
        }
    }
}

int main(void)
{
    static const char section[] = "hapi.mwmbl.org\0"
                                  "hen.wikipedia.org\0"
                                  "hde.wikipedia.org\0"
                                  "hes.wikipedia.org\0"
                                  "hfr.wikipedia.org\0"
                                  "hpl.wikipedia.org\0"
                                  "hru.wikipedia.org\0";
    stage_declares(section, sizeof section);
    reading();
    hosts();
    cleaning();
    blocked();
    long_ones();
    article_reading();
    addresses();
    outcomes();
    on_the_way();
    stopping();
    waiting();
    late_summaries();
    moving();
    codes();
    scrolling();
    asked_before();
    for (size_t i = 0; i < sizeof samples / sizeof *samples; i++)
        pictures(&samples[i]);
    words_fit();
    stage_close();
    TEST_END();
}
