/* Compile the callbacks here too, to inspect the open page and its links. */
#include "sumios.h"

static int crumbs; /* Bytes of an answer that come at once, or 0 for as many as fit. */
static int streams; /* How often something was asked for. */
static int asked_stream(const os_http_t *request, size_t most)
{
    os_http_t r = *request;
    streams++;
    if (crumbs)
        r.limit = (size_t)crumbs;
    return os_http_stream(&r, most);
}

#define app_browser observed
#define os_http_stream asked_stream
#include "app.c"
#undef app_browser
#undef os_http_stream
#include "../reader/test_pictures.h"
#include "stage/stage.h"
#include "test.h"
#include "test_pictures.h"
#include "test_drawing.h"

static browser_t *mind;
static web_page_t laid; /* A page that was laid out without the app. */
static void spy_open(void *app, int64_t now)
{
    mind = app;
    observed.open(app, now);
}

static void begin(void)
{
    static os_app_t spy;
    spy = observed;
    spy.open = spy_open;
    stage_open(&spy);
    stage_wait(60);
}

static void fresh(void)
{
    release(&laid.file);
    stage_close();
    stage_forget();
    stage_card_in(true);
    stage_agrees(true);
    stage_services(true);
    stage_language("pl");
    begin();
}

static void press(unsigned code)
{
    stage_press(code, 0);
    stage_wait(120);
}

static const char *sent(void)
{
    const os_http_t *r = stage_http_sent(NULL);
    return r ? r->url : "";
}

/* Opens what was typed or selected and looks before anything else can be asked for. */
static void opens(const char *url)
{
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(sent(), url));
    stage_wait(120);
}

static void give_moon(void)
{
    stage_http(200, "image/jpeg", moon_jpg, sizeof moon_jpg);
}

static void links(void)
{
    char url[ADDRESS];
    const char *base = "https://abc.org/a/b/p?q=q";
    CHECK(address(url, base, "../x?q=//&b=2#local"));
    CHECK(!strcmp(url, "https://abc.org/a/x?q=//&b=2"));
    CHECK(address(url, base, "?lang=pl"));
    CHECK(!strcmp(url, "https://abc.org/a/b/p?lang=pl"));
    CHECK(address(url, base, "//ALT.example/./docs/.././img/."));
    CHECK(!strcmp(url, "https://alt.example/img/"));
    CHECK(address(url, base, "../../../tędy"));
    CHECK(!strcmp(url, "https://abc.org/t%C4%99dy"));
    CHECK(address(url, NULL, "HTTP://ABC.ORG/a/.."));
    CHECK(!strcmp(url, "https://abc.org/"));
    CHECK(!address(url, base, "javascript:alert(1)"));
    CHECK(!address(url, base, "mailto:help@example.org"));
    CHECK(!address(url, base, "https://guest@abc.org/"));
    CHECK(!address(url, base, "#top"));
    CHECK(!address(url, base, "a\r\nb"));
    CHECK(!address(url, base, "\\\\x.example"));
    char very_long[ADDRESS + 1];
    memset(very_long, 'x', ADDRESS);
    very_long[ADDRESS] = 0;
    CHECK(!address(url, base, very_long));
}

static const char article[] =
    "<!doctype html><title>Miasto &amp; las</title>"
    "<style>body{display:none}</style><script> if (x < 7) alert('x');</script>"
    "<!-- hidden > <a href='/trap'>trap</a> -->"
    "<h1>Szlaki nad Wisłą</h1><p>Spacer zaczynamy przy moście. "
    "Po drodze mijamy <a HREF='../mapa?a=1&amp;b=2#top'>starą przystań</a>, a potem wieżę.</p>"
    "<img src='kreska.png' alt=''><img src='widok.jpg' alt='Widok na rzekę'>"
    "<ul><li>Odległość &#8211; 8 km</li><li>Powrót autobusem</li></ul>"
    "<a href='javascript:alert(1)'>Bez skryptu</a>";

static void navigation(void)
{
    fresh();
    CHECK(stage_picture("home"));
    stage_type("szlaki.example/dzien/1");
    stage_http_text(200, "text/html; charset=utf-8", article);
    opens("https://szlaki.example/dzien/1");
    CHECK_EQ(mind->mode, READ_VIEW);
    if (mind->mode != READ_VIEW)
        return;
    CHECK(!strcmp(current(mind)->title, "Miasto & las"));
    CHECK(!strcmp(mind->row[0].text, "Szlaki nad Wisłą"));
    CHECK_EQ(mind->row[0].style, TITLE_TEXT);
    CHECK(!*mind->target && stage_picture("text"));
    /* The text is there first. Its picture is asked for, and reading does not wait for it. */
    CHECK(!strcmp(sent(), "https://szlaki.example/dzien/widok.jpg"));
    CHECK_EQ(mind->job, COMING);
    press('b');
    CHECK_EQ(saved_slot(current(mind)->url), 0);
    press(OS_KEY_TAB);
    CHECK(!strcmp(mind->target, "https://szlaki.example/mapa?a=1&b=2"));
    CHECK(stage_picture("article"));
    int from = current(mind)->link;
    stage_press(OS_KEY_ENTER, 0);
    stage_http_text(302, "text/html", "https://mapy.example/foo/mapa");
    stage_wait(120);
    CHECK_EQ(mind->mode, REQUEST_VIEW);
    CHECK(!strcmp(sent(), "https://mapy.example/foo/mapa"));
    stage_http_text(200, "text/html", "<a href='dalej'>Drugi dzień</a>");
    stage_wait(180);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!*mind->target);
    press(OS_KEY_DOWN);
    CHECK(!strcmp(mind->target, "https://mapy.example/foo/dalej"));
    stage_services(false);
    press(OS_KEY_ESC);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK_EQ(current(mind)->link, from);
    CHECK(!strcmp(mind->target, "https://szlaki.example/mapa?a=1&b=2"));
    press(OS_KEY_TAB);
    CHECK(!strcmp(mind->target, "https://szlaki.example/dzien/widok.jpg"));
    give_moon();
    press(OS_KEY_ENTER);
    stage_wait(1500);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(current(mind)->image);
    CHECK(stage_picture("image"));
    press(OS_KEY_ESC);
    press('l');
    CHECK(mind->select_all && !strcmp(mind->field, "https://szlaki.example/dzien/1"));
    press(OS_KEY_ESC);
    press('n');
    CHECK(!*mind->field);
    press(OS_KEY_TAB);
    CHECK_EQ(mind->choice, 0);
    CHECK(!strcmp(mind->work.start.site[0].name, "Miasto & las"));
    CHECK(stage_picture("bookmarks"));
    stage_close();
    begin();
    press(OS_KEY_TAB);
    CHECK(!strcmp(mind->field, "https://szlaki.example/dzien/1"));
    stage_http_text(200, "text/plain", "2 < 3\n<tag> &amp;");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(mind->row[1].text, "<tag> &amp;"));
    press('b');
    CHECK_EQ(saved_slot("https://szlaki.example/dzien/1"), -1);
}

static void previews(void)
{
    /* A white 100 by 140 grayscale image, filter 0 on every row. */
    static const uint8_t sample[] = {
        137, 80,  78,  71,  13,  10, 26,  10,  0,   0,   0,   13,  73,  72,  68,  82,  0,
        0,   0,   100, 0,   0,   0,  140, 8,   0,   0,   0,   0,   175, 158, 83,  103, 0,
        0,   0,   74,  73,  68,  65, 84,  120, 218, 237, 205, 33,  1,   0,   0,   0,   2,
        32,  255, 159, 214, 23,  38, 56,  64,  122, 16,  137, 68,  34,  145, 72,  36,  18,
        137, 68,  34,  145, 72,  36, 18,  137, 68,  34,  145, 72,  36,  18,  137, 68,  34,
        145, 72,  36,  18,  137, 68, 34,  145, 72,  36,  18,  137, 68,  34,  145, 72,  36,
        18,  137, 68,  34,  145, 72, 126, 201, 0,   177, 250, 124, 123, 125, 22,  71,  208,
        0,   0,   0,   0,   73,  69, 78,  68,  174, 66,  96,  130};
    fresh();
    stage_type("site.example/page");
    stage_http_text(200, "text/html", "<img src='/sample.png' alt='Snow'>");
    press(OS_KEY_ENTER);
    press(OS_KEY_TAB);
    CHECK(!strcmp(mind->target, "https://site.example/sample.png"));
    /* Before it is there, Enter fetches it. */
    stage_press(OS_KEY_ENTER, 0);
    stage_http(200, "image/png", sample, sizeof sample);
    stage_wait(1200);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(current(mind) && current(mind)->image);
    CHECK_EQ(stage_pixels()[240 * 72 + 120], 0xffff);
    CHECK_EQ(stage_pixels()[240 * 72 + 60], 0);
    press(OS_KEY_ESC);
    stage_press(OS_KEY_ENTER, 0);
    stage_http(200, "image/png", sample, 14);
    stage_wait(120);
    CHECK_EQ(mind->mode, NOTICE_VIEW);
    press(OS_KEY_ESC);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(mind->target, "https://site.example/sample.png"));
}

/* A sentence keeps its links, and each key goes where it says. */
static void sentences(void)
{
    fresh();
    stage_type("site.example/tea");
    stage_http_text(
        200, "text/html",
        "<h2>Tea</h2><p>(<a href='/a'>Green</a>), <a href='/b'>black</a> or <a href='/c'>white "
        "tea with a name that takes two lines</a>.</p><h3>Water</h3><p>Boil it.</p>"
        "<ol><li><a href='/d'>Kettle</a><li>Cup</ol><table><tr><td>One<td>two</table>");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    const web_row_t *row = mind->row;
    CHECK(!strncmp(row[1].text, "(Green), black or white", 23));
    CHECK_EQ(row[1].spans, 3);
    CHECK(row[1].span[0].from == 1 && row[1].span[0].to == 6);
    CHECK_EQ(row[1].span[2].link, row[2].span[0].link);
    CHECK(row[0].start && !row[2].start);
    CHECK_EQ(row[3].style, HEADING_TEXT);
    CHECK(row[5].bullet && row[5].item && !row[4].item);
    CHECK_EQ(current(mind)->count, 8);
    press(OS_KEY_TAB);
    CHECK(!strcmp(mind->target, "https://site.example/a"));
    press(OS_KEY_TAB);
    press(OS_KEY_TAB);
    CHECK(!strcmp(mind->target, "https://site.example/c"));
    CHECK(stage_picture("links"));
    press(OS_KEY_DOWN);
    CHECK(!strcmp(mind->target, "https://site.example/d"));
    CHECK_EQ(current(mind)->top, 0);
    press(OS_KEY_DOWN);
    CHECK_EQ(current(mind)->top, 1);
    press(OS_KEY_DOWN);
    CHECK(!strcmp(row[5].text, "One two"));
    stage_press(OS_KEY_TAB, OS_SHIFT);
    CHECK(!strcmp(mind->target, "https://site.example/c"));
    press(OS_KEY_UP);
    CHECK(!strcmp(mind->target, "https://site.example/a") || current(mind)->top == 1);
}

static void long_page(void)
{
    fresh();
    stage_type("site.example/long");
    char text[12000] = "";
    for (int i = 0; i < 380; i++)
        strcat(text, "<p>część tekstu</p>");
    strcat(text, "<a href='end'>Ostatni link</a>");
    stage_http_text(200, "text/html", text);
    press(OS_KEY_ENTER);
    stage_wait(500);
    CHECK_EQ(mind->mode, READ_VIEW);
    if (mind->mode != READ_VIEW)
        return;
    CHECK_EQ(current(mind)->count, 381);
    press(OS_KEY_RIGHT);
    CHECK_EQ(current(mind)->top, VISIBLE);
    press(OS_KEY_LEFT);
    CHECK_EQ(current(mind)->top, 0);
    for (int i = 0; i < 65 && !*mind->target; i++)
        press(OS_KEY_TAB);
    CHECK(!strcmp(mind->target, "https://site.example/end"));
    CHECK_EQ(current(mind)->top, 381 - VISIBLE);
    stage_press(OS_KEY_TAB, OS_SHIFT);
    CHECK_EQ(current(mind)->top, 381 - 2 * VISIBLE);
    press(OS_KEY_TAB);
    press(OS_KEY_TAB);
    CHECK_EQ(current(mind)->top, 0);
}

static void history(void)
{
    fresh();
    stage_type("first.example");
    for (int i = 1; i <= 5; i++) {
        char page[128];
        snprintf(page, sizeof page, "<a href='/%d'>page %d</a>", i + 1, i);
        stage_http_text(200, "text/html", page);
        if (i > 1)
            press(OS_KEY_TAB);
        press(OS_KEY_ENTER);
        CHECK_EQ(mind->mode, READ_VIEW);
        CHECK_EQ(mind->depth, i > HISTORY ? HISTORY : i);
    }
    stage_http_text(200, "text/plain", "updated");
    press('r');
    CHECK_EQ(mind->depth, HISTORY);
    CHECK(!strcmp(mind->row[0].text, "updated"));
    stage_services(false);
    press(OS_KEY_ESC);
    CHECK(!strcmp(mind->row[0].text, "page 4"));
    press(OS_KEY_ESC);
    CHECK(!strcmp(mind->row[0].text, "page 3"));
    press(OS_KEY_ESC);
    CHECK_EQ(mind->mode, HOME_VIEW);
}
static void search(void)
{
    fresh();
    stage_type("mały las");
    stage_http_text(
        200, "application/json",
        "[{\"url\":\"https://site.example/park\",\"title\":[{\"value\":\"Zielony park\"}]},"
        "{\"url\":\"https://www.lasy.example/male\",\"title\":[{\"value\":\"Małe lasy w środku "
        "miasta i ich mieszkańcy\"}]},"
        "{\"url\":\"https://spacery.example/\",\"title\":[{\"value\":\"Spacery\"}]}]");
    press(OS_KEY_ENTER);
    CHECK(!strcmp(sent(), "https://api.mwmbl.org/api/v1/search/?s=ma%C5%82y%20las"));
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(mind->row[0].text, "Zielony park"));
    CHECK(!strcmp(mind->target, "https://site.example/park"));
    CHECK(!strcmp(mind->row[1].text, "site.example"));
    CHECK_EQ(mind->row[1].style, NOTE_TEXT);
    CHECK(!strcmp(mind->row[4].text, "lasy.example"));
    CHECK(!strcmp(current(mind)->title, "mały las"));
    CHECK(stage_picture("results"));
    press('l');
    CHECK(mind->select_all && !strcmp(mind->field, "mały las"));
    CHECK(stage_picture("edit"));
    press(OS_KEY_ESC);
    stage_http_text(200, "text/html", "<p>Park</p>");
    press(OS_KEY_ENTER);
    CHECK(!strcmp(sent(), "https://site.example/park"));
    CHECK(!strcmp(mind->row[0].text, "Park"));
}

static void errors(void)
{
    fresh();
    stage_type("example.org");
    stage_agrees(false);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, NOTICE_VIEW);
    CHECK(mind->notice && !strcmp(mind->notice, T(DENIED)));
    CHECK(stage_picture("denied"));
    press(OS_KEY_ESC);
    stage_agrees(true);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, REQUEST_VIEW);
    CHECK(stage_picture("loading"));
    press(OS_KEY_ESC);
    CHECK_EQ(mind->mode, HOME_VIEW);
    stage_http_text(404, "text/html", "missing");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, NOTICE_VIEW);
    CHECK_EQ(mind->status, 404);
    press(OS_KEY_ESC);
    stage_http_text(200, "application/octet-stream", "binary");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, NOTICE_VIEW);
    press(OS_KEY_ESC);
    stage_http_text(301, "", "http://bad.example/");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, NOTICE_VIEW);
    press(OS_KEY_ESC);
    for (int i = 0; i < 6; i++) {
        stage_http_text(302, "", "https://loop.example/");
        if (!i)
            press(OS_KEY_ENTER);
        else
            stage_wait(80);
    }
    CHECK_EQ(mind->mode, NOTICE_VIEW);
    press(OS_KEY_ESC);
    stage_card_in(false);
    stage_http_text(200, "text/html", "missing card");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, NOTICE_VIEW);
    CHECK(mind->notice && !strcmp(mind->notice, T(CARD)));
    stage_card_in(true);
}

static void boundaries(void)
{
    fresh();
    char text[PIECE_SIZE * 2 + 128];
    const char *tail = "Żółw &amp; ryba</p><a href='../photos/1'>Zdjęcie</a>";
    memset(text, ' ', sizeof text);
    strcpy(text + PIECE_SIZE - 1, tail);
    stage_type("test.example/dir/");
    stage_http_text(200, "text/html", text);
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(mind->row[0].text, "Żółw & ryba"));
    press(OS_KEY_TAB);
    CHECK(!strcmp(mind->target, "https://test.example/photos/1"));
    html_t parser = {0};
    web_page_t page = {.file = os_open("", OS_TEMP)};
    parser.page = &page;
    strcpy(parser.base, "https://abc.example/");
    const char *tiny = "<base href='/new/'><h2>2 < 3</h2><a href='child?a=1&amp;b=2'>A &amp; B</a>";
    for (const char *s = tiny; *s; s++)
        html_feed(&parser, s, 1);
    CHECK(html_finish(&parser));
    CHECK(!strcmp(parser.rows[0].text, "2 < 3"));
    CHECK(!strcmp(parser.rows[1].text, "A & B"));
    char words[64];
    asked(words, sizeof words, SEARCH_URL "ma%C5%82y%20las");
    CHECK(!strcmp(words, "mały las"));
    asked(words, 4, SEARCH_URL "ma%C5%82y");
    CHECK(!strcmp(words, "ma"));
    CHECK(is_query(" kot ") && is_query("dr. kot") && !is_query("kot.example"));
    CHECK(!strcmp(parser.links, "https://abc.example/new/child?a=1&b=2"));
    release(&page.file);
}

/* Real sites: menus before the text, tables that lay out a list, and code. */
static void layouts(void)
{
    fresh();
    stage_type("site.example/plan");
    stage_http_text(200, "text/html",
                    "<nav><ul><li><a href='/1'>One</a><li><a href='/2'>Two</a></ul></nav><main>"
                    "<h1>Plan</h1><table><tr><td>1.</td><td><a href='/up'><div></div></a></td><td>"
                    "<a href='/first'>First</a></td></tr></table><pre>a = 1;\nb = 2;</pre>"
                    "<p>Six</p><p>Seven</p><p>Eight</p></main>");
    press(OS_KEY_ENTER);
    CHECK_EQ(current(mind)->body, 2);
    CHECK_EQ(current(mind)->top, 2);
    const web_row_t *row = mind->row;
    CHECK(!strcmp(row[0].text, "Plan"));
    CHECK(!strcmp(row[1].text, "1. First"));
    CHECK(!strcmp(row[2].text, "a = 1;") && !strcmp(row[3].text, "b = 2;"));
    press(OS_KEY_UP);
    CHECK_EQ(current(mind)->top, 1);
    CHECK(!strcmp(row[0].text, "Two"));
    press('n');
    stage_type("site.example/long");
    stage_http_text(200, "text/html",
                    "<main><h1>Tree</h1><ul><li>Dansk<li>Deutsch<li>Eesti<li>English<li>Suomi</ul>"
                    "<p>Short.</p><p>A paragraph that is long enough to fill more than one line of "
                    "the screen.</p><p>Another one.</p></main>");
    press(OS_KEY_ENTER);
    /* The title comes down to the text, and the languages stay above. */
    CHECK_EQ(current(mind)->body, 6);
    CHECK_EQ(current(mind)->count, 11);
    press(OS_KEY_LEFT);
    CHECK(!strcmp(row[0].text, "Dansk") && !strcmp(row[5].text, "Short."));
    press(OS_KEY_RIGHT);
    CHECK(!strcmp(row[1].text, "Tree") && !strncmp(row[2].text, "A paragraph", 11));
    /* Two links that only the style of the site sets apart, and one within a word. */
    press('n');
    stage_type("news.ycombinator.com/");
    stage_http_text(200, "text/html",
                    "<title>Hacker News</title><b><a href='/news'>Hacker News</a></b><a "
                    "href='/newest'>new</a> | re<a href='/x'>read</a>");
    press(OS_KEY_ENTER);
    CHECK(!strcmp(row[0].text, "Hacker News new | reread"));
    /* A suggested site that gets a bookmark keeps one tile. */
    press('b');
    press('n');
    CHECK_EQ(mind->work.start.sites, 2);
    CHECK(!strcmp(mind->work.start.site[0].name, "Hacker News") &&
          !strcmp(mind->work.start.site[1].name, "Example"));
    press(OS_KEY_TAB);
    press(OS_KEY_TAB);
    CHECK_EQ(mind->choice, STARS + 1);
}

/* --- Pictures on the page --- */

/* Lays out a page without the app and keeps what it made. */
static html_t parser;

static void lay_out(const char *html)
{
    release(&laid.file);
    laid = (web_page_t){.file = os_open("", OS_TEMP)};
    memset(&parser, 0, sizeof parser);
    parser.page = &laid;
    strcpy(parser.base, "https://a.example/p/");
    html_feed(&parser, html, (int)strlen(html));
    CHECK(html_finish(&parser));
}

/* The address of the first picture, "" without one. */
static const char *chosen(const char *html)
{
    lay_out(html);
    return laid.pictures ? parser.links + parser.table[0].address - 1 : "";
}

static web_row_t laid_row(int i)
{
    web_row_t r = {0};
    CHECK(i < laid.count && read_rows(&laid, i, 1, &r));
    return r;
}

static void choosing(void)
{
    static const struct {
        const char *html, *address;
    } pages[] = {
        {"<img src=a.jpg>", "https://a.example/p/a.jpg"},
        {"<img src='a.jpg?x=1&amp;y=2'>", "https://a.example/p/a.jpg?x=1&y=2"},
        /* The smallest that is wide enough, else the widest. */
        {"<img src='o.jpg' srcset='a.jpg 120w, b.jpg 330w,c.jpg 1200w'>",
         "https://a.example/p/b.jpg"},
        {"<img src='o.jpg' srcset='c.jpg 1200w, b.jpg 640w'>", "https://a.example/p/b.jpg"},
        {"<img srcset='a.jpg 120w, b.jpg 200w'>", "https://a.example/p/b.jpg"},
        {"<img src='o.jpg' srcset='a.jpg 1.5x, b.jpg 2x'>", "https://a.example/p/o.jpg"},
        {"<img srcset='/w_300,h_200/a.jpg 300w, /w_900,h_600/a.jpg 900w'>",
         "https://a.example/w_300,h_200/a.jpg"},
        {"<img srcset='a.jpg,\n b.jpg 2x'>", "https://a.example/p/a.jpg"},
        {"<img src='big-1200x800.jpg' srcset='small-300x200.jpg, big-1200x800.jpg 2x'>",
         "https://a.example/p/small-300x200.jpg"},
        /* A format that can be read. */
        {"<picture><source type='image/webp' srcset='a.webp 300w'><source type='image/jpeg' "
         "srcset='b.jpg 300w, c.jpg 900w'><img src='d.jpg' alt='x'></picture>",
         "https://a.example/p/b.jpg"},
        {"<picture><source srcset='a.avif'><img src='d.png' alt='x'></picture>",
         "https://a.example/p/d.png"},
        {"<img src='a.jpg?format=webp' srcset='b.jpg?auto=webp 500w'>",
         "https://a.example/p/b.jpg?auto=webp"},
        {"<img src='photo.jpg.webp'>", "https://a.example/p/photo.jpg"},
        {"<img src='a.webp' alt='x'>", ""},
        /* The real address of one that loads late. */
        {"<img src='data:image/gif;base64,R0lGODlhAQABAAAAACw=' data-src='a.jpg'>",
         "https://a.example/p/a.jpg"},
        {"<img data-lazy-src='a.jpg'>", "https://a.example/p/a.jpg"},
        {"<img src='/placeholder.png' data-srcset='a.jpg 300w, b.jpg 900w'>",
         "https://a.example/p/a.jpg"},
        {"<img src='a.jpg' data-src='b.jpg'>", "https://a.example/p/a.jpg"},
        {"<img src='data:image/png;base64,AAAA' alt='x'>", ""},
        /* Decoration. */
        {"<img src='a.jpg' alt=''>", ""},
        {"<img src='a.jpg' alt>", ""},
        {"<img src='a.jpg' width='16' height=16>", ""},
        {"<img src='pixel-1x1.png'>", "https://a.example/p/pixel-1x1.png"},
        {"<img src='dot-24x24.png'>", ""},
        {"<img src='a.jpg' aria-hidden='true'>", ""},
        {"<nav><img src='a.jpg' alt='x'></nav>", ""},
        {"<img src='javascript:x.jpg' alt='x'>", ""},
    };
    for (size_t i = 0; i < sizeof pages / sizeof *pages; i++) {
        const char *got = chosen(pages[i].html);
        if (strcmp(got, pages[i].address))
            printf("%s\n  gives %s\n", pages[i].html, got);
        CHECK(!strcmp(got, pages[i].address));
    }
    /* What a list holds does not have to fit anywhere. */
    static char text[40000];
    strcpy(text, "<img class='");
    memset(text + strlen(text), 'c', 5000);
    strcat(text, "' srcset='");
    for (int i = 1; i < 90; i++) {
        size_t n = strlen(text);
        snprintf(text + n, sizeof text - n, "https://b.example/%0200d.jpg %dw, ", i, i * 100);
    }
    strcat(text, "' alt='Tom &amp; J&quot;'>");
    const char *got = chosen(text);
    CHECK(strlen(got) > 200 && !strcmp(got + strlen(got) - 7, "003.jpg"));
    CHECK(!strcmp(laid_row(5).text, "Tom & J\""));
    memset(text, 0, sizeof text);
    strcpy(text, "<img alt=x src='https://b.example/");
    memset(text + strlen(text), 'x', 2000);
    strcat(text, ".jpg'><p>after</p>");
    CHECK(!*chosen(text) && !strcmp(laid_row(0).text, "after"));
}

/* Rows of pictures and the words around them. */
static void arranging(void)
{
    /* A narrow one has its description beside it, and the rest of that below. */
    lay_out("<p>One</p><img src=a.jpg width=600 height=800 alt='A tower'><p>Two</p>");
    CHECK_EQ(parser.table[0].w, 59);
    CHECK_EQ(parser.table[0].h, SHOWN_H);
    CHECK_EQ(laid.count, 2 + SHOWN_ROWS);
    web_row_t r = laid_row(1);
    CHECK(r.picture == 1 && !r.part && r.start && r.left == 59 + BESIDE_GAP);
    CHECK(!strcmp(r.text, "A tower") && r.style == NOTE_TEXT);
    r = laid_row(5);
    CHECK(r.picture == 1 && r.part == 4 && !r.start && !*r.text && r.spans == 1);
    CHECK(!strcmp(laid_row(6).text, "Two") && laid_row(6).start);
    /* One of an unknown size has all the room, and its description is below. */
    lay_out("<img src=a.jpg alt='A tower'>Two");
    CHECK(parser.table[0].w == LINE_W && parser.table[0].h == SHOWN_H);
    CHECK(!strcmp(laid_row(5).text, "A tower") && !laid_row(5).start && !laid_row(5).picture);
    CHECK(!strcmp(laid_row(6).text, "Two"));
    /* Small ones keep their size, and no row stays nearly empty. */
    lay_out("<img src=a.jpg width=40 height=50>");
    CHECK(parser.table[0].rows == 3 && parser.table[0].h == 45 && parser.table[0].w == 36);
    lay_out("<img src=a.jpg width=2000 height=300>");
    CHECK(parser.table[0].w == 185 && parser.table[0].h == 28 && parser.table[0].rows == 2);
    /* A caption is better than the description, and its links stay. */
    lay_out("<figure><a href='/wiki/File:Fox.jpg'><img src=fox-400x300.jpg alt='Red thing'></a>"
            "<figcaption>A <a href='/fox'>fox</a> in the snow of a very long winter</figcaption>"
            "</figure><p>Text</p>");
    r = laid_row(0);
    CHECK(!strncmp(r.text, "A fox in", 8) && r.spans == 2 && r.span[1].from == 2);
    CHECK_EQ(r.span[0].link, parser.table[0].address);
    CHECK(laid_row(1).picture && *laid_row(1).text && !laid_row(1).start);
    CHECK_EQ(laid.count, SHOWN_ROWS + 1);
    /* A picture that is a link to something else goes there. */
    lay_out("<a href='/story'><img src=a.jpg alt='Big news'><h3>Big news</h3></a>");
    r = laid_row(0);
    CHECK(r.picture && r.span[0].link != parser.table[0].address);
    CHECK(!strcmp(parser.links + r.span[0].link - 1, "https://a.example/story"));
    /* The title says the same as the description, so that is there once. */
    r = laid_row(5);
    CHECK(!strcmp(r.text, "Big news") && r.style == HEADING_TEXT && r.spans == 1 && r.start);
    CHECK_EQ(laid.count, 6);
    lay_out("<img src=a.jpg alt='Big bear'><p>Big news</p>");
    CHECK(!strcmp(laid_row(5).text, "Big bear") && !strcmp(laid_row(6).text, "Big news"));
    lay_out("<img src=a.jpg alt='Big bear'>Big <b>news</b>");
    CHECK(!strcmp(laid_row(5).text, "Big bear") && !strcmp(laid_row(6).text, "Big news"));
    /* The copy for browsers without scripts is the same picture. */
    lay_out("<img src='data:,' data-src=a.jpg alt=A><noscript><img src=a.jpg alt=A></noscript>"
            "<noscript><img src=b.jpg alt=B></noscript>");
    CHECK_EQ(laid.pictures, 1);
    lay_out("<img src=a.webp alt=A><noscript><img src=a.jpg alt=A></noscript>");
    CHECK(laid.pictures == 1 && laid.count == 6);
    /* A format that does not open is a line of text and no link. */
    lay_out("<p>One</p><img src=a.svg alt='A map of all the paths that go around the lake'>");
    r = laid_row(1);
    CHECK(r.style == IMAGE_TEXT && r.bullet && !r.spans && strstr(r.text, "…"));
    CHECK(laid.count == 2 && !laid.pictures);
    /* In a link its description is what there is to read, unless there are words. */
    lay_out("<a href=/x><img src=a.webp></a> <a href=/y><img src=b.webp>Lake</a>");
    CHECK(!strcmp(laid_row(0).text, "Obraz Lake") || !strcmp(laid_row(0).text, "Image Lake"));
    lay_out("<li><img src=a.jpg width=90 height=90 alt='A'>B");
    CHECK(laid_row(0).picture && !laid_row(0).bullet && laid_row(5).bullet);
}

/* A page waits for no picture, and they come from the screen outwards. */
static void photos(void)
{
    fresh();
    stage_type("szlaki.example/noc");
    stage_http_text(200, "text/html",
                    "<title>Nocny szlak</title><h1>Nocny szlak</h1><figure><img src=/start.jpg "
                    "srcset='/start-300.jpg 300w, /start-900.jpg 900w' width=300 height=200 "
                    "alt='Noc'><figcaption>Księżyc nad <a href=/gran>północną granią</a>, kwadrans "
                    "po wschodzie</figcaption></figure><p>Idziemy bez latarek.</p>"
                    "<p>a</p><p>b</p><p>c</p><p>d</p><p>e</p><p>f</p><p>g</p>"
                    "<figure><a href=/album><img src=/las.jpg width=150 height=200></a>"
                    "<figcaption>Las przed <a href=/swit>świtem</a>, widok ze szczytu w stronę "
                    "doliny</figcaption></figure><p>h</p><p>i</p>");
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(40);
    CHECK_EQ(mind->mode, READ_VIEW);
    if (mind->mode != READ_VIEW)
        return;
    CHECK(!strcmp(mind->row[0].text, "Nocny szlak"));
    stage_wait(200);
    CHECK(!strcmp(sent(), "https://szlaki.example/start-300.jpg"));
    CHECK_EQ(mind->picture[0].state, WAITING);
    CHECK(stage_picture("waiting"));
    /* While it comes, keys work at once. */
    unsigned drawn = stage_drawn();
    stage_press(OS_KEY_DOWN, 0);
    CHECK(current(mind)->link && stage_drawn() > drawn);
    stage_press(OS_KEY_UP, 0);
    give_moon();
    stage_wait(60);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(current(mind)->top > 0);
    press(OS_KEY_LEFT);
    stage_wait(1000);
    CHECK_EQ(mind->picture[0].state, PHOTO);
    /* A progressive photo does not have to come whole. */
    CHECK(mind->picture[0].size <= sizeof moon_jpg);
    current(mind)->link = 0;
    press(OS_KEY_LEFT);
    CHECK(stage_picture("page"));
    /* The next one is asked for before anybody gets there. */
    CHECK(!strcmp(sent(), "https://szlaki.example/las.jpg"));
    give_moon();
    stage_wait(1000);
    CHECK_EQ(mind->picture[1].state, PHOTO);
    CHECK_EQ(mind->job, IDLE);
    CHECK(mind->due == OS_NEVER);
    press(OS_KEY_RIGHT);
    press(OS_KEY_RIGHT);
    press(OS_KEY_TAB);
    press(OS_KEY_TAB);
    CHECK(!strcmp(mind->target, "https://szlaki.example/swit"));
    CHECK(stage_picture("beside"));
    stage_press(OS_KEY_TAB, OS_SHIFT);
    CHECK(!strcmp(mind->target, "https://szlaki.example/album"));
    /* From here on without the network. */
    stage_services(false);
    press(OS_KEY_LEFT);
    press(OS_KEY_LEFT);
    press(OS_KEY_TAB);
    CHECK(!strcmp(mind->target, "https://szlaki.example/start-300.jpg"));
    CHECK(stage_picture("selected"));
    press(OS_KEY_ENTER);
    stage_wait(1000);
    CHECK(mind->mode == READ_VIEW && current(mind)->image && current(mind)->w == 203);
    press(OS_KEY_ESC);
    CHECK_EQ(mind->picture[0].state, PHOTO);
    CHECK_EQ(mind->picture[1].state, PHOTO);
    stage_services(true);
    press('n');
    stage_type("other.example");
    stage_http_text(200, "text/html", "<p>Other</p>");
    press(OS_KEY_ENTER);
    press(OS_KEY_ESC);
    CHECK(mind->row[0].text[0] && mind->picture[0].state == PHOTO && mind->job == IDLE);
}

/* A page that a picture belongs to can close at any moment. */
static void leaving(void)
{
    fresh();
    stage_type("site.example/a");
    stage_http_text(200, "text/html",
                    "<a href=/b>B</a><img src=1.jpg alt=One><img src=2.jpg alt=Two><p>End</p>");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->job, COMING);
    press(OS_KEY_TAB);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!strcmp(sent(), "https://site.example/b"));
    stage_http_text(200, "text/html", "<p>B</p>");
    stage_wait(200);
    CHECK(mind->mode == READ_VIEW && mind->depth == 2 && mind->job == IDLE);
    press(OS_KEY_ESC);
    stage_wait(200);
    CHECK(!strcmp(sent(), "https://site.example/1.jpg"));
    give_moon();
    stage_wait(100);
    CHECK_EQ(mind->job, MAKING);
    press(OS_KEY_ESC);
    CHECK(mind->mode == HOME_VIEW && mind->job == IDLE);
    /* The start screen asks for nothing. */
    stage_wait(2000);
    CHECK(!strcmp(sent(), "https://site.example/1.jpg"));
    stage_type("site.example/a");
    stage_http_text(200, "text/html", "<img src=1.jpg alt=One><p>End</p>");
    press(OS_KEY_ENTER);
    stage_close();
    begin();
    CHECK_EQ(mind->mode, HOME_VIEW);
}

/* Servers that send something else, and how much a page may take. */
static void refused(void)
{
    fresh();
    stage_type("site.example/a");
    stage_http_text(200, "text/html",
                    "<img src=1.jpg alt=One width=200 height=40><img src=2.jpg alt=Two width=200 "
                    "height=40><img src=3.jpg alt=Three width=200 height=40><img src=4.jpg "
                    "alt=Four width=200 height=40><img src=5.jpg alt=Five width=200 height=40>"
                    "<img src=6.jpg alt=Six width=200 height=40>");
    press(OS_KEY_ENTER);
    stage_http_text(404, "text/html", "missing");
    stage_wait(120);
    CHECK_EQ(mind->picture[0].state, LEFT_OUT);
    CHECK(stage_picture("missing"));
    stage_http_text(200, "image/jpeg", "<html>No pictures for strangers</html>");
    stage_wait(120);
    CHECK_EQ(mind->picture[1].state, LEFT_OUT);
    /* A few steps to the picture are fine. */
    stage_http_text(302, "", "https://cdn.example/3.jpg");
    stage_wait(60);
    CHECK(!strcmp(sent(), "https://cdn.example/3.jpg"));
    give_moon();
    stage_wait(1000);
    CHECK_EQ(mind->picture[2].state, PHOTO);
    for (int i = 0; i < 4; i++) {
        stage_http_text(302, "", "https://loop.example/");
        stage_wait(60);
    }
    CHECK_EQ(mind->picture[3].state, LEFT_OUT);
    /* A picture that is cut off in the middle still shows nothing wrong. */
    stage_http(200, "image/jpeg", moon_jpg, 900);
    stage_wait(1000);
    CHECK_EQ(mind->picture[4].state, LEFT_OUT);
    current(mind)->spent = PICTURES_LIMIT - 4000;
    stage_wait(200);
    stage_press(OS_KEY_ESC, 0);
    stage_type("site.example/b");
    stage_http_text(200, "text/html", "<img src=1.jpg alt=One><img src=2.jpg alt=Two>");
    stage_press(OS_KEY_ENTER, 0);
    current(mind)->spent = PICTURES_LIMIT - 4000;
    stage_wait(300);
    CHECK(mind->picture[0].state == LEFT_OUT && mind->picture[1].state == LEFT_OUT);
    CHECK(!strcmp(sent(), "https://site.example/b"));
    /* Enter still opens it, with the patience of somebody who asked for it. */
    press(OS_KEY_TAB);
    stage_press(OS_KEY_ENTER, 0);
    give_moon();
    stage_wait(1000);
    CHECK(current(mind)->image);
    press(OS_KEY_ESC);
    press(OS_KEY_ESC);
    /* Offline is no fault of the picture. */
    stage_type("site.example/c");
    stage_services(false);
    stage_http_text(200, "text/html", "<img src=1.jpg alt=One><img src=2.jpg alt=Two>");
    press(OS_KEY_ENTER);
    CHECK(mind->picture[0].state == WAITING && current(mind)->still && mind->due == OS_NEVER);
    /* The next screen tries again. One that never answers does not hold up the others. */
    stage_services(true);
    press(OS_KEY_RIGHT);
    stage_wait(500);
    CHECK_EQ(mind->job, COMING);
    stage_wait(16000);
    CHECK(mind->job == COMING && mind->which == 0 && mind->picture[1].state == LEFT_OUT);
    /* Thirty pictures: the first have room, the others are links. */
    press(OS_KEY_ESC);
    char page[4096] =
        "<main><p>1</p><p>A paragraph that is long enough to take two lines here.</p><p></p>";
    for (int i = 0; i < 30; i++) {
        size_t n = strlen(page);
        snprintf(page + n, sizeof page - n, "<img src=%d.jpg alt=No%d width=90 height=90>", i, i);
    }
    lay_out(page);
    CHECK_EQ(laid.pictures, PICTURES);
    web_row_t r = laid_row(laid.count - 1);
    CHECK(r.style == IMAGE_TEXT && r.spans == 1 && !strcmp(r.text, "No29") && !r.picture);
}

/* Turning a page does not cut a picture for good. */
static void turning(void)
{
    fresh();
    stage_type("site.example/a");
    stage_services(false);
    stage_http_text(200, "text/html",
                    "<p>1</p><p>2</p><p>3</p><img src=a.jpg width=300 height=200><p>4</p><p>5</p>"
                    "<p>6</p><p>7</p><p>8</p>");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->row[5].part, 2);
    press(OS_KEY_RIGHT);
    CHECK_EQ(current(mind)->top, 3);
    CHECK(mind->row[0].picture && !mind->row[0].part);
    press(OS_KEY_RIGHT);
    CHECK_EQ(current(mind)->top, 7);
    press(OS_KEY_LEFT);
    /* Row 7 was the first, so the screen before may begin at 1. That cuts nothing. */
    CHECK_EQ(current(mind)->top, 1);
    press(OS_KEY_LEFT);
    press(OS_KEY_TAB);
    /* A selected picture comes onto the screen as a whole, and only once. */
    CHECK_EQ(current(mind)->top, 2);
    CHECK(!strcmp(mind->target, "https://site.example/a.jpg"));
    press(OS_KEY_TAB);
    CHECK(!*mind->target);
    press(OS_KEY_RIGHT);
    press(OS_KEY_UP);
    CHECK_EQ(mind->mode, READ_VIEW);
}

/* The icon of a saved site, taken while its page is open. */
static void icons(void)
{
    fresh();
    static const char page[] =
        "<title>Szlaki</title><link rel='mask-icon' href='/m.svg'><link rel=icon sizes=16x16 "
        "type='image/png' href='/16.png'><link rel='apple-touch-icon' sizes='180x180' "
        "href='/180.png'><link rel='icon' type='image/png' sizes='48x48' href='/48.png'><link "
        "rel=icon href=/favicon.ico><p>Szlaki</p>";
    stage_type("szlaki.example");
    stage_http_text(200, "text/html", page);
    press(OS_KEY_ENTER);
    /* Nobody saved the page, so nobody needs its icon. */
    CHECK(!strcmp(sent(), "https://szlaki.example/") || !strcmp(sent(), "https://szlaki.example"));
    press('b');
    stage_wait(300);
    CHECK(!strcmp(sent(), "https://szlaki.example/48.png"));
    stage_http(200, "image/png", mountain_png, sizeof mountain_png);
    stage_wait(300);
    size_t size = 0;
    CHECK(stage_file_bytes("/browser/site0.icon", &size) && size == sizeof(icon_file_t));
    CHECK_EQ(mind->job, IDLE);
    press('n');
    press(OS_KEY_TAB);
    CHECK(mind->work.start.site[0].icon && !mind->work.start.site[1].icon);
    CHECK(stage_picture("icons"));
    /* It is there the next time as well, and nothing is asked for. */
    stage_http_text(200, "text/html", page);
    press(OS_KEY_ENTER);
    stage_wait(500);
    CHECK(strcmp(sent(), "https://szlaki.example/48.png"));
    press('b');
    CHECK(!stage_file_bytes("/browser/site0.icon", &size));
    /* A file that belongs to another page is not taken. */
    press('b');
    stage_wait(300);
    CHECK(!strcmp(sent(), "https://szlaki.example/48.png"));
    stage_http_text(404, "", "");
    stage_wait(300);
    CHECK_EQ(mind->slot, NONE);
    stage_bytes("/browser/site0.icon", "ICO1....", 8);
    press('n');
    CHECK(!mind->work.start.site[0].icon);
}

/* Pages that are empty without their scripts. */
static void frames(void)
{
    fresh();
    stage_type("szlaki.example/app");
    stage_http_text(
        200, "text/html",
        "<title>Aplikacja</title><meta name=description content='Krótki opis strony.'><script "
        "type='application/ld+json'>{\"@graph\":[{\"@type\":\"Organization\",\"name\":\"X\"},"
        "{\"@type\":\"NewsArticle\",\"headline\":\"Zima na szlaku &amp; w "
        "dolinie\",\"articleBody\":"
        "\"Śnieg spadł w nocy.\\n\\n\\u003cp\\u003eRano było <b>-12</b> stopni i 2 < 3.\\u003c/p"
        "\\u003e Szlak jest &quot;przetarty&quot;.\"}]}</script><script src=app.js></script><div "
        "id=root></div><p>Ładowanie…</p>");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    if (mind->mode != READ_VIEW)
        return;
    const web_row_t *row = mind->row;
    CHECK(!strncmp(row[0].text, "Zima na szlaku & w", 18) && row[0].style == TITLE_TEXT);
    CHECK(!strcmp(row[1].text, T(SCRIPTS)) && row[1].style == NOTE_TEXT);
    CHECK(!strcmp(row[2].text, "Śnieg spadł w nocy."));
    CHECK(!strcmp(row[3].text, "Rano było -12 stopni i 2 < 3."));
    CHECK(!strcmp(row[4].text, "Szlak jest \"przetarty\"."));
    CHECK(stage_picture("scripts"));
    CHECK(!strcmp(row[5].text, "Ładowanie…"));
    /* With text of its own the page does not show the article twice. */
    static char page[2000];
    strcpy(page, "<h1>Zima</h1><script type='application/ld+json'>{\"articleBody\":\"Ukryte\"}"
                 "</script><p>");
    for (int i = 0; i < 40; i++)
        strcat(page, "prawdziwy tekst ");
    lay_out(page);
    for (int i = 0; i < laid.count; i++)
        CHECK(!strstr(laid_row(i).text, "Ukryte"));
    CHECK(laid_row(0).style == TITLE_TEXT && !strncmp(laid_row(1).text, "prawdziwy", 9));
    /* Only a description, and the picture that stands for the page. */
    lay_out(
        "<meta property='og:title' content='Domki'><meta property='og:description' "
        "content='Tysiące domków.'><meta property='og:image' content='/d.jpg'><script>x</script>");
    CHECK(!strcmp(laid_row(0).text, "Domki") && laid_row(2).picture);
    CHECK(!strcmp(laid_row(7).text, "Tysiące domków.") && laid.count == 8);
    /* An article whose own pictures cannot be read has that one under its title. */
    strcpy(page, "<meta property='og:type' content='article'><meta property='og:image' "
                 "content='/d.jpg'><h1>Zima</h1><img src=a.webp alt='Zima w lesie'><p>");
    for (int i = 0; i < 40; i++)
        strcat(page, "prawdziwy tekst ");
    lay_out(page);
    CHECK(!strcmp(laid_row(0).text, "Zima") && laid_row(1).picture == 1);
    CHECK_EQ(laid_row(6).style, IMAGE_TEXT);
    /* A page with nothing at all says why. */
    lay_out("<div id=root></div><script src=app.js></script>");
    CHECK(laid.count == 1 && !strcmp(laid_row(0).text, T(SCRIPTS)) && laid.frame);
    lay_out("<script type='application/ld+json'>{\"articleBody\":\"Urwane");
    CHECK(laid.count == 2);
    lay_out("<script type='application/ld+json'>{\"articleBody\":\"Urwane</script>Dalej");
    CHECK(laid.count == 3);
}

/* Nothing that a server sends may upset the layout. */
static void nonsense(void)
{
    static const char seed[] =
        "<main><h1>A</h1><link rel=icon href=i.png><picture><source srcset='a.webp 1w, b.jpg 300w'>"
        "<img src='c.jpg' alt='One two' width=300 height=200></picture><figure><img "
        "data-src='d-90x90"
        ".png' alt='Three'><figcaption>Three <a href=x>x</a></figcaption></figure><script type='"
        "application/ld+json'>{\"headline\":\"H\",\"articleBody\":\"B <p>c</p> &amp; "
        "d\\n\"}</script>"
        "<a href=/y><img src=e.webp alt='Five'>Five</a><noscript><img src=f.jpg alt=F></noscript>"
        "<p>Text of the page &amp; more of it, which is long enough.</p><p>End</p></main>";
    uint32_t h = 1;
    for (int i = 0; i < 1500; i++) {
        char text[sizeof seed];
        memcpy(text, seed, sizeof seed);
        for (int k = 0; k < 1 + i % 7; k++) {
            h = h * 1664525 + 1013904223;
            size_t at = (h >> 8) % (sizeof seed - 1);
            static const char odd[] = "<>'\"= /,&;\\{}\n\377a0";
            if (h >> 28 & 1)
                text[at] = odd[(h >> 20) % (sizeof odd - 1)];
            else
                text[at] = text[(h >> 12) % (sizeof seed - 1)];
        }
        lay_out(text);
        for (int k = 0; k < laid.count; k++) {
            web_row_t r = laid_row(k);
            CHECK(r.spans <= SPANS && r.picture <= laid.pictures);
        }
        for (int k = 0; k < laid.pictures; k++)
            CHECK(laid_row(parser.table[k].row).picture == k + 1);
    }
    /* A tag that is full before, inside or after a value. The rest of it does not count. */
    static char full[TAG_MAX + 64];
    for (int i = TAG_MAX - 40; i < TAG_MAX + 4; i++) {
        memset(full, 'x', (size_t)i);
        memcpy(full, "<p ", 3);
        strcpy(full + i, " src=\"abcdefghij\" srcset=\"k 1w, l 2w\" id=m>Text");
        lay_out(full);
        CHECK(parser.tag_size < TAG_MAX && laid.count == 1);
        CHECK(!strcmp(laid_row(0).text, "Text"));
    }
}

#include "test_css.h"
#include "test_forms.h"
#include "test_gzip.h"
#include "test_looks.h"
#include "test_scripts.h"

/* The pictures of the Store in English. */
static void showcase(void)
{
    fresh();
    stage_close();
    stage_language("en");
    begin();
    CHECK(stage_picture("home-en"));
    stage_type("night hikes");
    stage_http_text(
        200, "application/json",
        "[{\"url\":\"https://trails.example/night\",\"title\":[{\"value\":\"Night hikes for "
        "beginners\"}]},"
        "{\"url\":\"https://www.stars.example/walks\",\"title\":[{\"value\":\"Walks under the "
        "stars\"}]},"
        "{\"url\":\"https://owls.example/\",\"title\":[{\"value\":\"Where owls live\"}]}]");
    press(OS_KEY_ENTER);
    CHECK(stage_picture("results-en"));
    stage_http_text(200, "text/html",
                    "<title>Night hikes</title><h1>Night hikes</h1><figure><img src=/moon.jpg "
                    "width=300 height=200><figcaption>The moon over the <a href=/ridge>north "
                    "ridge</a>, an hour after dusk</figcaption></figure><p>Bring water.</p>");
    press(OS_KEY_ENTER);
    give_moon();
    stage_wait(1000);
    CHECK(stage_picture("page-en"));
    go_to("trails.example/join",
          "<title>Join a hike</title><h1>Join a hike</h1><form action=https://forms.example/join "
          "method=post><p>Your name</p><input name=who><select name=day><option>Friday night"
          "<option>Saturday night</select><p><input type=checkbox name=lamp checked> I have a "
          "lamp</p><button>Join</button></form>");
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    stage_type("Alice");
    press(OS_KEY_ENTER);
    CHECK(stage_picture("form-en"));
    press(OS_KEY_TAB);
    press(OS_KEY_TAB);
    press(OS_KEY_ENTER);
    CHECK(stage_picture("ask-en"));
    press(OS_KEY_ESC);
    press('n');
    stage_type("stars.example/");
    stage_http_cookies("sid=1; Path=/\nlang=en; Path=/\n");
    stage_http_text(200, "text/html", "<p>Hello</p>");
    press(OS_KEY_ENTER);
    press('k');
    press(OS_KEY_ENTER);
    CHECK(stage_picture("cookies-en"));
}

/* What a program would read is shown as it is, and so is text of any other kind. */
static void other_text(void)
{
    static const char *const types[] = {"application/json", "application/problem+json", "text/csv"};
    for (int i = 0; i < 3; i++) {
        fresh();
        stage_type("site.example/data");
        stage_http_text(200, types[i], "{\"a\": 1,\n\"b\": \"<i>\"}");
        press(OS_KEY_ENTER);
        CHECK(mind->mode == READ_VIEW && !strcmp(mind->row[1].text, "\"b\": \"<i>\"}"));
    }
}

int main(void)
{
    static const char section[] = "h*\0h+\0";
    stage_declares(section, sizeof section);
    links();
    navigation();
    history();
    previews();
    sentences();
    long_page();
    search();
    errors();
    boundaries();
    layouts();
    choosing();
    arranging();
    photos();
    drawings();
    leaving();
    refused();
    turning();
    icons();
    frames();
    nonsense();
    site_colours();
    packed_sites();
    forms();
    form_looks();
    scripts_alone();
    scripts_asked();
    scripts_more();
    scripts_data();
    scripts_fail();
    showcase();
    other_text();
    release(&laid.file);
    stage_close();
    TEST_END();
}
