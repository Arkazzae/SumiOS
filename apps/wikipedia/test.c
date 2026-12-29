#include "test.h"
#include "stage/stage.h"
#include "text.h"
#include "words.h"
#include <string.h>
extern const os_app_t app_wikipedia;

/* The texts are written for this test. */
static const char lighthouse[] =
    "Latarnia morska – wieża ze światłem, które w nocy wskazuje statkom drogę do portu.\\n\\n\\n"
    "== Światło ==\\nSoczewka zbiera promienie w wąski snop. Obraca się na łożysku i z daleka "
    "widać "
    "krótkie błyski.\\n\\n\\n=== Soczewka Fresnela ===\\nSkłada się z pierścieni szkła, dlatego "
    "jest lekka mimo swojej wielkości.\\n\\n\\n== Obsługa ==\\nDawniej w wieży mieszkał latarnik z "
    "rodziną. Dziś światłem steruje automat, a latarnik zagląda tam kilka razy w roku. Wiele wież "
    "można zwiedzać. Ze szczytu widać wtedy morze, port i dachy miasteczka.\\n\\n\\n"
    "== Zobacz też ==\\n\\n\\n== Przypisy ==";
static const char mayak[] =
    "Маяк – башня с ярким огнём, который ночью показывает кораблям путь в гавань. Каждый маяк "
    "мигает "
    "по-своему, и моряк узнаёт его издалека.\\n\\n\\n== Свет ==\\nЛинза собирает лучи в узкий "
    "сноп.\\n\\n\\n== Смотритель ==\\nРаньше он жил прямо в башне.";
static const char found[] =
    "{\"pages\":[{\"id\":101,\"key\":\"x\",\"title\":\"Latarnia\",\"excerpt\":\"a "
    "\\\"title\\\":\\\"b\","
    "\"matched_title\":null,\"description\":\"źródło światła na "
    "ulicy\",\"thumbnail\":{\"width\":60}},"
    "{\"id\":102,\"title\":\"Latarnia morska\",\"description\":\"wieża ze światłem dla statków\"},"
    "{\"id\":103,\"title\":\"Latarnictwo\",\"description\":null},"
    "{\"id\":104,\"title\":\"Latarnik\",\"description\":\"opiekun latarni, który mieszkał w wieży "
    "i "
    "pilnował ognia\"}]}";
static const char marine[] =
    "{\"pages\":[{\"id\":102,\"title\":\"Latarnia morska\",\"description\":"
    "\"wieża ze światłem dla statków\"}]}";
static const char none[] = "{\"pages\":[]}";

static char body[32768];

static const char *url(void)
{
    const os_http_t *r = stage_http_sent(NULL);
    return r ? r->url : "";
}
static void json(int status, const char *text)
{
    stage_http_text(status, "application/json", text);
}
static const char *page(unsigned id, const char *title, const char *text)
{
    snprintf(
        body, sizeof body,
        "{\"batchcomplete\":true,\"query\":{\"pages\":[{\"pageid\":%u,\"ns\":0,\"title\":\"%s\","
        "\"extract\":\"%s\"}]}}",
        id, title, text);
    return body;
}
static void fresh(const char *language, bool waits)
{
    stage_close();
    stage_forget();
    stage_language(language);
    stage_services(waits);
    stage_open(&app_wikipedia);
    stage_wait(100);
}
static void drop(const char *path)
{
    os_remove(path);
}
static void empty_card(void)
{
    static const char *const files[] = {"/wiki/pl/Latarnia morska.txt",
                                        "/wiki/pl/Latarnia.txt",
                                        "/wiki/ru/Маяк.txt",
                                        "/wiki/pl/Długi.txt",
                                        "/wiki/pl/Znaki.txt",
                                        "/wiki/pl/AC_DC.txt",
                                        "/wiki/pl/Stare miasto.txt",
                                        "/wiki/pl/Zegar.txt",
                                        "/wiki/morze.swk",
                                        "/wiki/broken.swk"};
    stage_card_in(true);
    for (size_t i = 0; i < sizeof files / sizeof *files; i++)
        drop(files[i]);
}
/* No part of a file stays behind. */
static bool clean(void)
{
    int at = 0;
    bool folder;
    size_t size;
    const void *data;
    const char *path;
    while ((path = stage_card_next(&at, &folder, &data, &size)))
        if (strstr(path, ".part"))
            return false;
    return true;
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
/* Whether there is anything but paper from row `y` to row `end`. */
static bool drawn_between(int y, int end)
{
    const uint16_t *p = stage_pixels();
    for (int i = 240 * y; i < 240 * end; i++)
        if (p[i] != 0xffff)
            return true;
    return false;
}
static uint16_t pixel(int x, int y)
{
    return stage_pixels()[240 * y + x];
}
enum { ON_LINK = 0x3339 }; /* 0x3366cc */

static void results(void)
{
    stage_type("latar");
    json(200, found);
    stage_wait(500);
}

static void starting(void)
{
    fresh("en", true);
    CHECK(stage_typing());
    CHECK(stage_picture("start"));
    for (int i = 0; i < LANGUAGES; i++) {
        fresh(languages[i], true);
        CHECK(pictured("start", languages[i]));
    }
    /* A language that Wikipedia is not read in here. */
    fresh("xx", true);
    stage_type("a");
    stage_wait(500);
    CHECK(strstr(url(), "https://en.wikipedia.org/") == url());
    stage_close();
    /* Esc leaves only when nothing is typed. */
    fresh("pl", true);
    stage_type("a");
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

static void searching(void)
{
    char before[600];
    fresh("pl", true);
    strcpy(before, url());
    stage_type("łó");
    stage_wait(100);
    CHECK(stage_picture("typing"));
    stage_wait(300);
    CHECK(!strcmp(url(), before)); /* Not in the middle of typing. */
    stage_type("d");
    stage_wait(400);
    CHECK(!strcmp(url(), before));
    stage_wait(60);
    CHECK(!strcmp(url(),
                  "https://pl.wikipedia.org/w/rest.php/v1/search/title?q=%C5%82%C3%B3d&limit=8"));
    CHECK(!strcmp(stage_http_sent(NULL)->headers,
                  "User-Agent: SumiOS-Wikipedia/2.0 (+https://github.com/Arkazzae/SumiOS)\r\n"));
    /* Nothing is said and nothing moves in the first 0.4 s. */
    look();
    stage_wait(350);
    CHECK(same());
    stage_wait(500);
    CHECK(!same());
    CHECK(stage_picture("waiting"));
    /* It moves about 30 times in a second. More often, drawing would take the time that the
     * connection needs. */
    int moves = 0;
    for (int i = 0; i < 125; i++) {
        look();
        stage_wait(8);
        moves += !same();
    }
    CHECK(moves >= 20 && moves <= 31);
    CHECK(!drawn_between(37, 73));

    /* A key drops the request, and the answer to it with it. */
    stage_type("ź w");
    json(200, found);
    stage_wait(100);
    CHECK(!drawn_between(37, 73));
    stage_wait(500);
    CHECK(strstr(url(), "/title?q=%C5%82%C3%B3d%C5%BA%20w&limit=8"));
    /* A space more asks nothing new, and the rows stay while the next answer is awaited. */
    fresh("pl", true);
    results();
    CHECK(stage_picture("results"));
    strcpy(before, url());
    look();
    stage_type(" ");
    stage_wait(600);
    CHECK(!strcmp(url(), before));
    stage_type("m");
    CHECK(!memcmp(screen + 240 * 91, stage_pixels() + 240 * 91, 240 * 11 * 2));
    stage_wait(500);
    CHECK(strstr(url(), "q=latar%20m&"));
    CHECK(!memcmp(screen + 240 * 91, stage_pixels() + 240 * 91, 240 * 11 * 2));
    json(200, marine);
    stage_wait(100);
    CHECK(memcmp(screen + 240 * 91, stage_pixels() + 240 * 91, 240 * 11 * 2));
    /* Without a query they go at once. */
    stage_press(OS_KEY_ESC, 0);
    stage_wait(300);
    stage_type("7");
    stage_wait(300);
    CHECK(!drawn_between(37, 87)); /* A digit pulls no volume. */
    stage_wait(200);
    CHECK(strstr(url(), "q=7&"));

    static const struct {
        const char *type, *url, *answer;
    } looked[] = {
        {"faro", "https://es.wikipedia.org/w/rest.php/v1/search/title?q=faro&limit=8",
         "{\"pages\":[{\"id\":7,\"title\":\"Faro\",\"description\":\"torre con luz para los "
         "barcos\"},{\"id\":8,\"title\":\"Faro (Portugal)\",\"description\":\"ciudad de "
         "Portugal\"},{\"id\":9,\"title\":\"Farola\"}]}"},
        {"phare", "https://fr.wikipedia.org/w/rest.php/v1/search/title?q=phare&limit=8",
         "{\"pages\":[{\"id\":7,\"title\":\"Phare\",\"description\":\"tour munie d’une lumière "
         "pour les navires\"},{\"id\":8,\"title\":\"Phare (automobile)\",\"description\":"
         "\"éclairage d’un véhicule\"},{\"id\":9,\"title\":\"Pharéole\"}]}"},
        {"маяк",
         "https://ru.wikipedia.org/w/rest.php/v1/search/title?q=%D0%BC%D0%B0%D1%8F%D0%BA&limit=8",
         "{\"pages\":[{\"id\":7,\"title\":\"Маяк\",\"description\":\"башня с огнём для "
         "кораблей\"},{\"id\":8,\"title\":\"Маяк (радиостанция)\",\"description\":"
         "\"московская радиостанция\"},{\"id\":9,\"title\":\"Маяковская\"}]}"},
        {"leuchtturm", "https://de.wikipedia.org/w/rest.php/v1/search/title?q=leuchtturm&limit=8",
         "{\"pages\":[{\"id\":7,\"title\":\"Leuchtturm\",\"description\":\"Seezeichen mit Licht\"},"
         "{\"id\":8,\"title\":\"Leuchtturmwärter\",\"description\":\"Beruf\"},"
         "{\"id\":9,\"title\":\"Leuchtturmprojekt\"}]}"},
    };
    _Static_assert(sizeof looked / sizeof *looked == LANGUAGES, "one per language");
    for (int i = 0; i < LANGUAGES; i++) {
        fresh(languages[i], true);
        stage_type(looked[i].type);
        json(200, looked[i].answer);
        stage_wait(500);
        CHECK(strstr(url(), looked[i].url));
        CHECK(pictured("results", languages[i]));
    }

    /* A title of 128 bytes and more is cut at a character. */
    fresh("pl", true);
    char row[600] = "{\"pages\":[{\"id\":5,\"title\":\"x";
    for (int i = 0; i < 100; i++)
        strcat(row, "ł");
    strcat(row, "\",\"description\":\"");
    for (int i = 0; i < 100; i++)
        strcat(row, "ż");
    strcat(row, "\"}]}");
    stage_type("xł");
    json(200, row);
    stage_wait(500);
    CHECK(pixel(0, 45) == ON_LINK);
    stage_press(OS_KEY_ENTER, 0);
    json(200, page(5, "x", "Tekst."));
    stage_wait(100);
    char path[200] = "/wiki/pl/x";
    for (int i = 0; i < 62; i++)
        strcat(path, "ł");
    strcat(path, ".txt");
    CHECK(stage_file_text(path));
    drop(path);
}

static void troubles(void)
{
    /* Not even the full text has it. */
    fresh("pl", true);
    stage_type("latxx");
    json(200, none);
    stage_wait(470);
    CHECK(strstr(url(), "/v1/search/page?q=latxx&limit=8"));
    CHECK(!drawn_between(37, 73));
    json(200, none);
    stage_wait(300);
    CHECK(stage_picture("nothing"));
    /* The full text has. */
    fresh("pl", true);
    stage_type("wieza");
    json(200, none);
    stage_wait(470);
    json(200, marine);
    stage_wait(100);
    CHECK(stage_picture("one"));
    /* No letter, no volume. */
    fresh("pl", true);
    stage_type("1234");
    json(200, none);
    stage_wait(470);
    json(200, none);
    stage_wait(100);
    look();

    fresh("pl", false);
    stage_type("latar");
    stage_wait(800);
    CHECK(stage_picture("offline"));
    static const struct {
        int status;
        const char *body;
    } busy[] = {
        {200, "{\"error\":{\"code\":\"too-busy\",\"info\":\"Later.\"}}"},
        {500, "{\"errorKey\":\"rest-search-error\",\"httpCode\":500}"},
        {429, ""},
        {503, "<html>"},
    };
    for (size_t i = 0; i < sizeof busy / sizeof *busy; i++) {
        fresh("pl", true);
        stage_type("latar");
        json(busy[i].status, busy[i].body);
        stage_wait(800);
        CHECK(stage_picture("busy"));
    }
    look();
    /* Enter asks again. */
    json(200, found);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(50);
    CHECK(stage_picture("results"));
    /* Rows of an older query do not stand in for the answer that failed. */
    stage_type("n");
    json(500, "");
    stage_wait(500);
    CHECK(pixel(0, 45) != ON_LINK);
    fresh("pl", true);
    stage_type("latar");
    json(500, "");
    stage_wait(800);
    look();
    /* A page of somebody else, an answer cut off, no connection. */
    static const char *const strange[] = {"<html>Log in</html>", "{\"pages\":[{\"id\":101,", "",
                                          "{}"};
    for (size_t i = 0; i <= sizeof strange / sizeof *strange; i++) {
        fresh("pl", true);
        stage_type("latar");
        if (i < sizeof strange / sizeof *strange)
            json(200, strange[i]);
        else
            stage_http(0, NULL, NULL, OS_FAILED_REQUEST);
        stage_wait(800);
        CHECK(!same()); /* Not "busy". */
        CHECK(drawn_between(41, 73) && pixel(0, 45) != ON_LINK);
    }
}

static void reading_languages(void)
{
    fresh("pl", true);
    results();
    stage_press(OS_KEY_TAB, 0);
    CHECK(!drawn_between(41, 73)); /* Numbers of the other Wikipedia. */
    stage_wait(500);
    CHECK(strstr(url(), "https://de.wikipedia.org/w/rest.php/v1/search/title?q=latar&") == url());
    stage_close();
    stage_open(&app_wikipedia);
    stage_type("x");
    stage_wait(500);
    CHECK(strstr(url(), "https://de.") == url());
    for (int i = 0; i < 5; i++)
        stage_press(OS_KEY_TAB, 0);
    stage_wait(500);
    CHECK(strstr(url(), "https://ru.") == url());
    stage_press(OS_KEY_TAB, 0);
    stage_wait(500);
    CHECK(strstr(url(), "https://en.") == url());
}

/* The file of an article as it has to be. */
static const char kept[] =
    "= Latarnia morska =\n''wieża ze światłem dla statków''\n"
    "Latarnia morska – wieża ze światłem, które w nocy wskazuje statkom drogę do portu.\n"
    "== Światło ==\nSoczewka zbiera promienie w wąski snop. Obraca się na łożysku i z daleka widać "
    "krótkie błyski.\n=== Soczewka Fresnela ===\nSkłada się z pierścieni szkła, dlatego jest lekka "
    "mimo swojej wielkości.\n== Obsługa ==\nDawniej w wieży mieszkał latarnik z rodziną. Dziś "
    "światłem steruje automat, a latarnik zagląda tam kilka razy w roku. Wiele wież można "
    "zwiedzać. "
    "Ze szczytu widać wtedy morze, port i dachy miasteczka.\n"
    "Źródło: pl.wikipedia.org, CC\u00a0BY-SA\u00a04.0\nhttps://pl.wikipedia.org/?curid=102\n";

static void open_second(void)
{
    results();
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
}
static void reading(void)
{
    empty_card();
    fresh("pl", true);
    open_second();
    CHECK(!stage_typing());
    CHECK(!strcmp(url(),
                  "https://pl.wikipedia.org/w/api.php?action=query&format=json&formatversion=2&"
                  "prop=extracts&explaintext=1&exsectionformat=wiki&pageids=102"));
    look();
    stage_wait(350); /* The title, and no word yet. */
    CHECK(same());
    stage_wait(700);
    CHECK(stage_picture("loading"));
    json(200, page(102, "Latarnia morska", lighthouse));
    stage_wait(100);
    CHECK(stage_picture("article"));
    const char *file = stage_file_text("/wiki/pl/Latarnia morska.txt");
    CHECK(file && !strcmp(file, kept));
    CHECK(clean());

    stage_press(OS_KEY_DOWN, 0);
    CHECK(stage_picture("page"));
    /* The page before a heading that was jumped to. */
    stage_press(OS_KEY_ENTER, 0);
    for (int i = 0; i < 3; i++)
        stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_LEFT, 0);
    CHECK(stage_picture("before"));
    stage_press(OS_KEY_LEFT, 0);
    stage_press(' ', 0);
    for (int i = 0; i < 6; i++)
        stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("end"));
    stage_press(OS_KEY_LEFT, 0);
    for (int i = 0; i < 8; i++)
        stage_press(OS_KEY_UP, 0);
    CHECK(stage_picture("article"));
    /* A held key turns pages too. */
    stage_hold(OS_KEY_DOWN, 1200);
    CHECK(stage_picture("end"));

    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("contents"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("end"));
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_ENTER, 0); /* Światło */
    look();
    stage_press(OS_KEY_LEFT, 0); /* Pages are laid out again from the beginning. */
    CHECK(!same());
    for (int i = 0; i < 3; i++)
        stage_press(OS_KEY_LEFT, 0);
    CHECK(stage_picture("article"));
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("article"));

    /* The same row, the same results. */
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_typing());
    CHECK(pixel(0, 45) != ON_LINK && pixel(0, 76) == ON_LINK);
    stage_press(OS_KEY_UP, 0);
    CHECK(pixel(0, 45) == ON_LINK);

    /* From the list of what was read, without the network. */
    stage_press(OS_KEY_ESC, 0);
    CHECK(pixel(0, 45) == ON_LINK);
    char before[600];
    strcpy(before, url());
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(50);
    CHECK(stage_picture("article"));
    CHECK(!strcmp(url(), before));
    stage_close();

    static const struct {
        const char *title, *what, *text;
    } read[] = {
        {"Faro", "torre con luz para los barcos",
         "Un faro es una torre con una luz potente que de noche enseña a los barcos el camino al "
         "puerto. Cada faro destella a su manera, y el marinero lo reconoce de lejos.\\n\\n\\n== Luz "
         "==\\nLa lente reúne los rayos en un haz estrecho."},
        {"Phare", "tour munie d’une lumière pour les navires",
         "Un phare est une tour munie d’une forte lumière qui, la nuit, montre aux navires la route "
         "du port. Chaque phare clignote à sa façon, et le marin le reconnaît de loin.\\n\\n\\n== "
         "Lumière ==\\nLa lentille rassemble les rayons en un faisceau étroit."},
        {"Маяк", "башня с огнём для кораблей", mayak},
        {"Leuchtturm", "Seezeichen mit Licht",
         "Ein Leuchtturm weist Schiffen nachts den Weg in den Hafen. Das Licht jedes Turms blinkt "
         "in einem eigenen Rhythmus. So lässt sich der Turm schon von Weitem erkennen.\\n\\n\\n== "
         "Licht ==\\nEine Linse bündelt die Strahlen zu einem schmalen Lichtkegel."},
    };
    _Static_assert(sizeof read / sizeof *read == LANGUAGES, "one per language");
    for (int i = 0; i < LANGUAGES; i++) {
        char hit[200];
        snprintf(hit, sizeof hit,
                 "{\"pages\":[{\"id\":7,\"title\":\"%s\",\"description\":\"%s\"}]}",
                 read[i].title, read[i].what);
        fresh(languages[i], true);
        stage_type(read[i].title);
        json(200, hit);
        stage_wait(500);
        stage_press(OS_KEY_ENTER, 0);
        json(200, page(7, read[i].title, read[i].text));
        stage_wait(100);
        CHECK(pictured("article", languages[i]));
    }
}

/* Each byte of a hard text at the end of a piece once. */
static void pieces(void)
{
    static char text[8192];
    static const char hard[] =
        "\\ud835\\udc00\\ud835\\udfd7ł\\u0142\\\"\\/\\\\ \\u03b8\\u200b ≤ 10\\u2076 "
        "жά λόγος ab\\u0301c † \xc5!";
    for (int pad = 0; pad < (int)sizeof hard + 90; pad++) {
        int n = 4096 - 91 - (int)sizeof hard + 1 + pad;
        fresh("pl", true);
        stage_type("znaki");
        json(200, "{\"pages\":[{\"id\":9,\"title\":\"Znaki\"}]}");
        stage_wait(500);
        memset(text, 'a', sizeof text);
        for (int i = 20; i < n; i += 21)
            text[i] = ' ';
        text[n - 1] = ' ';
        strcpy(text + n, hard);
        stage_press(OS_KEY_ENTER, 0);
        json(200, page(9, "Znaki", text));
        stage_wait(100);
        const char *file = stage_file_text("/wiki/pl/Znaki.txt");
        CHECK(file && strstr(file, "a A9łł\"/\\ theta <= 10^6 ж… abc + …!\nŹródło"));
        if (test_failures)
            return;
    }
}

/* Headings with nothing under them, at any level. */
static void headings(void)
{
    empty_card();
    fresh("pl", true);
    stage_press(OS_KEY_ENTER, 0);
    json(200, page(9, "Znaki",
                   "A\\n== B ==\\n=== C ===\\n==== D ====\\n== E ==\\n=== F ===\\n"
                   "=== G ===\\ng\\n=== H ===\\n== I ==\\ni == j\\n= k =\\n== L ==\\n"
                   "=== M ==="));
    stage_wait(100);
    const char *file = stage_file_text("/wiki/pl/Znaki.txt");
    CHECK(file &&
          strstr(file, "= Znaki =\nA\n== E ==\n=== G ===\ng\n== I ==\ni == j\n= k =\nŹródło"));
}

static void random_article(void)
{
    empty_card();
    fresh("pl", true);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(strstr(url(), "&exsectionformat=wiki&generator=random&grnnamespace=0&grnlimit=1"));
    CHECK(!drawn_between(0, 135)); /* It has no name yet. */
    stage_wait(1300);
    CHECK(stage_picture("random"));
    json(200, page(55, "AC\\/DC", "Zespół.\\nGra."));
    stage_wait(100);
    const char *file = stage_file_text("/wiki/pl/AC_DC.txt");
    CHECK(file &&
          !strcmp(file,
                  "= AC/DC =\nZespół.\nGra.\nŹródło: pl.wikipedia.org, CC\u00a0BY-SA\u00a04.0\n"
                  "https://pl.wikipedia.org/?curid=55\n"));
    /* Without a text, then another one. */
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ENTER, 0);
    json(200, "{\"query\":{\"pages\":[{\"pageid\":56,\"title\":\"Jan\"}]}}");
    stage_wait(300);
    CHECK(clean());
    CHECK(stage_picture("article-empty"));
    look();
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!same());
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_typing());
    CHECK(clean());
}

static void recent(void)
{
    static const os_time_t days[] = {{2026, 12, 14, 0, 10, 0, 0, 60},
                                     {2026, 12, 15, 1, 10, 0, 0, 60},
                                     {2026, 12, 16, 2, 10, 0, 0, 60},
                                     {2026, 12, 17, 3, 14, 5, 0, 60}};
    empty_card();
    stage_time(&days[1]);
    stage_file("/wiki/pl/Stare miasto.txt", "= Stare miasto =\nRynek.\n");
    stage_time(&days[0]);
    stage_file("/wiki/pl/Zegar.txt", "= Zegar =\nTarcza.\n");
    stage_time(&days[2]);
    stage_file("/wiki/pl/AC_DC.txt", "= AC/DC =\nZespół.\n");
    stage_file("/wiki/pl/Pusty.txt", "");
    stage_time(&days[3]);
    fresh("pl", true);
    CHECK(stage_picture("recent"));
    /* The last row, and no further. */
    for (int i = 0; i < 6; i++)
        stage_press(OS_KEY_DOWN, 0);
    CHECK(pixel(0, 41 + 3 * 23 + 4) == ON_LINK);
    /* What was read is found by any part of its title and without its marks, at once. */
    stage_type("miast");
    CHECK(pixel(0, 45) == ON_LINK);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!stage_typing());
    look();
    stage_press(OS_KEY_ESC, 0);
    CHECK(!same());
    drop("/wiki/pl/Pusty.txt");
}

static void failing(void)
{
    empty_card();
    fresh("pl", true);
    open_second();
    json(500, "");
    stage_wait(100);
    CHECK(stage_picture("article-failed"));
    stage_press(OS_KEY_ENTER, 0);
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(300);
    CHECK(stage_picture("article-offline"));
    json(200, page(102, "Latarnia morska", lighthouse));
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(stage_picture("article"));
    /* With a copy on the card a failure shows nothing of itself. */
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(strstr(url(), "pageids=102"));
    stage_http(0, NULL, NULL, OS_FAILED_REQUEST);
    stage_wait(100);
    CHECK(stage_picture("article"));
    /* After "no Wi-Fi" it opens without a request. */
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_http(0, NULL, NULL, OS_OFFLINE);
    stage_wait(100);
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("article"));
    stage_press(OS_KEY_ESC, 0);
    /* Offline, and the card has something: the rows and no complaint. */
    fresh("pl", false);
    stage_type("morska");
    stage_wait(600);
    CHECK(pixel(0, 45) == ON_LINK);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("article"));
    /* Leaving in the middle. */
    empty_card();
    fresh("pl", true);
    open_second();
    stage_wait(500);
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_typing());
    json(200, page(102, "Latarnia morska", lighthouse));
    stage_wait(100);
    CHECK(!stage_file_text("/wiki/pl/Latarnia morska.txt"));
    stage_press(OS_KEY_ENTER, 0);
    stage_close();
    CHECK(clean());
}

/* Names of Greek letters make a text of 24 KB and more out of an answer that fits the stage. */
static const char *long_text(void)
{
    static char text[20000];
    char *p = text, *end = text + sizeof text;
    p += snprintf(p, (size_t)(end - p), "Długi tekst.\\n\\n== Znaki ==\\n");
    for (int line = 0; p < end - 200; line++) {
        for (int i = 0; i < 12; i++)
            p += snprintf(p, (size_t)(end - p), "ε ");
        p += snprintf(p, (size_t)(end - p), "%d\\n", line);
        if (line % 40 == 39)
            p += snprintf(p, (size_t)(end - p), "\\n=== Dalej %d ===\\n", line);
    }
    snprintf(p, (size_t)(end - p), "Koniec.");
    return page(77, "Długi", text);
}
static void open_long(void)
{
    fresh("pl", true);
    stage_type("dlugi");
    json(200, "{\"pages\":[{\"id\":77,\"title\":\"Długi\"}]}");
    stage_wait(500);
    stage_press(OS_KEY_ENTER, 0);
    json(200, long_text());
}
static void to_the_end(void)
{
    do {
        look();
        stage_press(OS_KEY_DOWN, 0);
    } while (!same());
}
static void cards(void)
{
    size_t size;
    empty_card();
    open_long();
    stage_wait(500);
    CHECK(stage_file_bytes("/wiki/pl/Długi.txt", &size) && size > 40000);
    look();
    stage_press(OS_KEY_DOWN, 0);
    CHECK(!same());
    /* To a section behind the first 24 KB and one page back, which is in the section before. */
    stage_press(OS_KEY_ENTER, 0);
    for (int i = 0; i < 6; i++)
        stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_LEFT, 0);
    CHECK(stage_picture("section-before"));
    to_the_end();
    stage_press(OS_KEY_UP, 0);
    CHECK(!same());
    /* Away and back again with the card pulled out: the page stays. */
    stage_press(OS_KEY_ENTER, 0);
    stage_hold(OS_KEY_UP, 4000);
    stage_press(OS_KEY_ENTER, 0);
    stage_card_in(false);
    for (int i = 0; i < 400; i++)
        stage_press(OS_KEY_DOWN, 0);
    CHECK(stage_picture("card-out"));
    stage_card_in(true);
    look();
    stage_press(OS_KEY_DOWN, 0);
    CHECK(!same());
    stage_close();

    /* No card, a full one, one pulled out while the text arrives: the torn page says which. */
    static uint16_t ending[2][240 * 136];
    for (int i = 0; i < 4; i++) {
        empty_card();
        stage_card_space(i == 1 ? 0 : i == 2 ? 30 : 1 << 20);
        stage_card_in(i != 0);
        open_long();
        if (i == 3) {
            stage_wait(17);
            stage_card_in(false);
        }
        stage_wait(500);
        to_the_end();
        bool full = i == 1 || i == 2;
        if (i < 2)
            memcpy(ending[full], stage_pixels(), sizeof ending[full]);
        CHECK(!memcmp(ending[full], stage_pixels(), 240 * 135 * 2));
        if (i < 2)
            CHECK(stage_picture(full ? "card-full" : "no-card"));
        stage_card_in(true);
        stage_card_space(1 << 20);
        CHECK(!stage_file_bytes("/wiki/pl/Długi.txt", &size));
        stage_close();
    }
    /* What is short needs no card at all. */
    empty_card();
    stage_card_in(false);
    fresh("pl", true);
    open_second();
    json(200, page(102, "Latarnia morska", lighthouse));
    stage_wait(100);
    CHECK(stage_picture("article"));
    stage_card_in(true);

    /* The connection breaks off after two pieces, with the reader on the second page. */
    open_long();
    stage_wait(17);
    stage_press(OS_KEY_DOWN, 0);
    stage_http(0, NULL, NULL, OS_FAILED_REQUEST);
    stage_wait(100);
    CHECK(clean());
    to_the_end();
    CHECK(stage_picture("broken-off"));
    /* Enter asks for the same article again, and the pages before it still turn. */
    stage_press(OS_KEY_UP, 0);
    CHECK(!same());
    stage_press(OS_KEY_DOWN, 0);
    CHECK(same());
    stage_press(OS_KEY_ENTER, 0);
    CHECK(strstr(url(), "pageids=77"));
    json(200, page(77, "Długi", "Krótki."));
    stage_wait(100);
    CHECK(clean());
    CHECK(!same());
}

static void files_of_articles(void)
{
    static const char text[] = "Morze jest słone.\n\nMa fale i brzeg.";
    static const char *const titles[] = {"Morela", "Morze", "Morze Białe", "Mors"};
    unsigned char book[8 + 4 * 104 + sizeof text - 1] = "SWK1\4";
    for (int i = 0; i < 4; i++) {
        unsigned char *p = book + 8 + 104 * i;
        memcpy(p, titles[i], strlen(titles[i]));
        p[96] = 168;
        p[97] = 1;
        p[100] = sizeof text - 1;
    }
    memcpy(book + 424, text, sizeof text - 1);
    /* In the order of the index: Mors comes before Morze. */
    memcpy(book + 8 + 104, "Mors\0\0\0\0\0\0\0\0", 12);
    memcpy(book + 8 + 208, "Morze\0\0\0\0\0\0\0", 12);
    memcpy(book + 8 + 312, "Morze Białe", 13);
    empty_card();
    stage_bytes("/wiki/morze.swk", book, sizeof book);
    stage_bytes("/wiki/broken.swk", book, sizeof book - 1);
    fresh("pl", false);
    stage_type("morz");
    CHECK(stage_picture("set"));
    stage_wait(600); /* No Wi-Fi, no complaint. */
    CHECK(stage_picture("set"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("set-article"));
    CHECK(!stage_file_text("/wiki/pl/Morze.txt"));
    /* With the network the first two stay on top, and one title appears once. */
    fresh("pl", true);
    stage_type("morz");
    look();
    json(200, "{\"pages\":[{\"id\":1,\"title\":\"Morze Czarne\"},{\"id\":2,\"title\":\"Morze\","
              "\"description\":\"wielka słona woda\"}]}");
    stage_wait(500);
    CHECK(stage_picture("set-and-network"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(strstr(url(), "pageids=2"));
    stage_http(0, NULL, NULL, OS_FAILED_REQUEST);
    stage_wait(100);
    CHECK(stage_picture("set-article-described"));
}

/* More files than the list holds: the newest stay, whatever the order of the folder. */
static void many(void)
{
    char path[32], text[32];
    empty_card();
    for (int i = 0; i < 30; i++) {
        int k = i * 7 % 30;
        stage_time(&(os_time_t){2026, 12, 14, 0, 10, (uint8_t)k, 0, 60});
        snprintf(path, sizeof path, "/wiki/pl/n%02d.txt", k);
        snprintf(text, sizeof text, "= n%02d =\nTekst %d.\n", k, k);
        stage_file(path, text);
    }
    fresh("pl", false);
    stage_wait(200);
    for (int i = 0; i < 40; i++)
        stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    look();
    stage_press(OS_KEY_ESC, 0);
    stage_type("n06");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!stage_typing() && same());
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    stage_type("n05");
    CHECK(!drawn_between(41, 73));
    for (int i = 0; i < 30; i++) {
        snprintf(path, sizeof path, "/wiki/pl/n%02d.txt", i);
        drop(path);
    }
}

/* What stands on one line has room there in every language. */
static void words(void)
{
    static const struct {
        int text;
        os_font_t font;
        int room;
    } lines[] = {
        {TEXT_SEARCH, OS_FONT_15, 224 - 40 - 8 - 42},
        {TEXT_TOPIC, OS_FONT_17_BOLD, 216},
        {TEXT_NOTHING, OS_FONT_17_BOLD, 216},
        {TEXT_OFFLINE, OS_FONT_17_BOLD, 216},
        {TEXT_BUSY, OS_FONT_17_BOLD, 216},
        {TEXT_FAILED, OS_FONT_17_BOLD, 216},
        {TEXT_NO_TEXT, OS_FONT_17_BOLD, 216},
        {TEXT_CONTENTS, OS_FONT_17_BOLD, 216},
        {TEXT_RANDOM_HINT, OS_FONT_14, 216},
        {TEXT_OTHER_WORDS, OS_FONT_14, 216},
        {TEXT_CHECK_NETWORK, OS_FONT_14, 216},
        {TEXT_AGAIN, OS_FONT_14, 216},
        {TEXT_ANOTHER, OS_FONT_14, 216},
        {TEXT_GO_BACK, OS_FONT_14, 216},
        {TEXT_BROKEN_OFF, OS_FONT_17_BOLD, 216},
        {TEXT_NO_ROOM, OS_FONT_17_BOLD, 216},
        {TEXT_INSERT_CARD, OS_FONT_14, 216},
        {TEXT_FREE_CARD, OS_FONT_14, 216},
        {TEXT_NEEDS_CARD, OS_FONT_12, 178},
        {TEXT_ENTER_CONTENTS, OS_FONT_12, 178},
        {TEXT_RANDOM, OS_FONT_15_BOLD, 216},
    };
    for (size_t l = 0; l < TEXT_LANGUAGES; l++)
        for (size_t i = 0; i < sizeof lines / sizeof *lines; i++) {
            const char *t = text_in(text_codes[l], lines[i].text);
            int w = gfx_text_width(os_font(lines[i].font), t, strlen(t), 0);
            if (w > lines[i].room)
                printf("%s takes %d px of %d\n", t, w, lines[i].room);
            CHECK(w <= lines[i].room);
        }
}

int main(void)
{
    static const char section[] = "hen.wikipedia.org\0"
                                  "hpl.wikipedia.org\0"
                                  "hde.wikipedia.org\0"
                                  "hfr.wikipedia.org\0"
                                  "hes.wikipedia.org\0"
                                  "hit.wikipedia.org\0"
                                  "huk.wikipedia.org\0"
                                  "hru.wikipedia.org\0";
    stage_declares(section, sizeof section);
    starting();
    searching();
    troubles();
    reading_languages();
    reading();
    pieces();
    headings();
    random_article();
    recent();
    failing();
    cards();
    files_of_articles();
    many();
    words();
    stage_close();
    TEST_END();
}
