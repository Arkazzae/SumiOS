/* Compile the callbacks here too, to inspect the open page and its links. */
#define app_browser observed
#include "app.c"
#undef app_browser
#include "../reader/test_pictures.h"
#include "stage/stage.h"
#include "test.h"

static browser_t *mind;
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
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(sent(), "https://szlaki.example/dzien/1"));
    if (mind->mode != READ_VIEW)
        return;
    CHECK(!strcmp(current(mind)->title, "Miasto & las"));
    CHECK(!strcmp(mind->work.view.row[0].text, "Szlaki nad Wisłą"));
    CHECK_EQ(mind->work.view.row[0].style, TITLE_TEXT);
    CHECK(!*mind->target && stage_picture("page"));
    press('b');
    CHECK_EQ(saved_slot(current(mind)->url), 0);
    press(OS_KEY_TAB);
    CHECK(!strcmp(mind->target, "https://szlaki.example/mapa?a=1&b=2"));
    CHECK(stage_picture("article"));
    int from = current(mind)->link;
    stage_http_text(302, "text/html", "https://mapy.example/foo/mapa");
    press(OS_KEY_ENTER);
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
    stage_http(200, "image/jpeg", jpeg_small420, sizeof jpeg_small420);
    press(OS_KEY_ENTER);
    stage_wait(4500);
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
    CHECK(!strcmp(mind->site[0].name, "Miasto & las"));
    CHECK(stage_picture("bookmarks"));
    stage_close();
    begin();
    press(OS_KEY_TAB);
    CHECK(!strcmp(mind->field, "https://szlaki.example/dzien/1"));
    stage_http_text(200, "text/plain", "2 < 3\n<tag> &amp;");
    press(OS_KEY_ENTER);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(!strcmp(mind->work.view.row[1].text, "<tag> &amp;"));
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
    stage_http(200, "image/png", sample, sizeof sample);
    press(OS_KEY_ENTER);
    stage_wait(1200);
    CHECK_EQ(mind->mode, READ_VIEW);
    CHECK(current(mind) && current(mind)->image);
    CHECK_EQ(stage_pixels()[240 * 72 + 120], 0xffff);
    press(OS_KEY_ESC);
    stage_http(200, "image/png", sample, 14);
    press(OS_KEY_ENTER);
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
    const web_row_t *row = mind->work.view.row;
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
    CHECK(!strcmp(mind->work.view.row[0].text, "updated"));
    stage_services(false);
    press(OS_KEY_ESC);
    CHECK(!strcmp(mind->work.view.row[0].text, "page 4"));
    press(OS_KEY_ESC);
    CHECK(!strcmp(mind->work.view.row[0].text, "page 3"));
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
    CHECK(!strcmp(mind->work.view.row[0].text, "Zielony park"));
    CHECK(!strcmp(mind->target, "https://site.example/park"));
    CHECK(!strcmp(mind->work.view.row[1].text, "site.example"));
    CHECK_EQ(mind->work.view.row[1].style, NOTE_TEXT);
    CHECK(!strcmp(mind->work.view.row[4].text, "lasy.example"));
    CHECK(!strcmp(current(mind)->title, "mały las"));
    CHECK(stage_picture("results"));
    press('l');
    CHECK(mind->select_all && !strcmp(mind->field, "mały las"));
    CHECK(stage_picture("edit"));
    press(OS_KEY_ESC);
    stage_http_text(200, "text/html", "<p>Park</p>");
    press(OS_KEY_ENTER);
    CHECK(!strcmp(sent(), "https://site.example/park"));
    CHECK(!strcmp(mind->work.view.row[0].text, "Park"));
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
    CHECK(!strcmp(mind->work.view.row[0].text, "Żółw & ryba"));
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
    const web_row_t *row = mind->work.view.row;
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
    CHECK_EQ(current(mind)->body, 7);
    CHECK(!strncmp(mind->work.view.row[0].text, "Suomi", 5) || current(mind)->top <= 7);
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
    CHECK_EQ(mind->sites, 2);
    CHECK(!strcmp(mind->site[0].name, "Hacker News") && !strcmp(mind->site[1].name, "Example"));
    press(OS_KEY_TAB);
    press(OS_KEY_TAB);
    CHECK_EQ(mind->choice, STARS + 1);
}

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
                    "<title>Night hikes</title><h1>Night hikes</h1><p>Start an hour before dusk and "
                    "take a <a href='/lamps'>red lamp</a>. Your eyes need time to get used to the "
                    "dark.</p><img src='/moon.jpg' alt='Moon over the ridge'><p>Bring water.</p>");
    press(OS_KEY_ENTER);
    press(OS_KEY_TAB);
    CHECK(stage_picture("page-en"));
}

int main(void)
{
    static const char section[] = "h*\0";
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
    showcase();
    stage_close();
    TEST_END();
}
