#include <stdint.h>
#include <string.h>

#include "gfx/palette.h"
#include "player/tracks.h"
#include "radio.h"
#include "stage/stage.h"
#include "test.h"
#include "text.h"
#include "words.h"

extern const os_app_t app_radio;

/* --- Constants --- */

enum { PRESETS = 20 };

static void decode(const os_picture_t *p, uint16_t *out)
{
    for (int i = 0; i < OS_PICTURE_SIZE * OS_PICTURE_SIZE; i++)
        out[i] = p->colours[p->pixels[i / 2] >> (i & 1) * 4 & 15];
}

static void same_backdrop(const gfx_backdrop_t *want, const backdrop_t *got, const char *what)
{
    if (!memcmp(want, got, sizeof *got))
        return;
    printf("%s should be {{{", what);
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 5; x++)
            printf("{%d, %d, %d}%s", want->rgb[y][x][0], want->rgb[y][x][1], want->rgb[y][x][2],
                   x < 4   ? ", "
                   : y < 2 ? "}, {"
                           : "}}}\n");
    test_failures++;
}

/* The backgrounds are those the system would compute, and the starting list is stations.m3u. */
static void test_constants(void)
{
    static uint16_t pixels[OS_PICTURE_SIZE * OS_PICTURE_SIZE];
    gfx_backdrop_t want;
    char what[32];
    for (int i = 0; i < COVERS; i++) {
        decode(&radio_covers[i], pixels);
        gfx_palette(&(gfx_image_t){pixels, OS_PICTURE_SIZE, OS_PICTURE_SIZE, OS_PICTURE_SIZE},
                    &want);
        snprintf(what, sizeof what, "cover %d", i);
        same_backdrop(&want, &radio_backdrops[i], what);
    }
    for (int i = 0; i < LETTERS; i++) {
        gfx_palette_colour(radio_letters[i], &want);
        snprintf(what, sizeof what, "letter %d", i);
        same_backdrop(&want, &radio_backdrops[COVERS + i], what);
    }
    gfx_palette_colour(gfx_grey(8), &want);
    same_backdrop(&want, &radio_grey, "grey");

    static char file[FILE_MAX + 1];
    FILE *f = fopen(APP_FOLDER "/stations.m3u", "rb");
    CHECK(f);
    size_t n = f ? fread(file, 1, sizeof file - 1, f) : 0;
    if (f)
        fclose(f);
    file[n] = 0;
    CHECK(!strcmp(file, radio_starting));
}

/* Every text of the app fits under the dial in every language. */
static void test_texts(void)
{
    const gfx_font_t *font = os_font(OS_FONT_14), *bold = os_font(OS_FONT_17_BOLD);
    char out[96];
    for (int k = 0; k < TEXT_LANGUAGES; k++) {
        const char *lang = text_codes[k];
        for (int id = TEXT_CONNECTING; id < TEXT_COUNT; id++) {
            const char *t = text_in(lang, (text_t)id);
            int w = gfx_text_width(id == TEXT_NO_STATIONS || id == TEXT_UNREADABLE ? bold : font, t,
                                   strlen(t), 0);
            if (w > 216)
                printf("%s: \"%s\" is %d px wide\n", lang, t, w);
            CHECK(w <= 216);
        }
        for (int n = 1; n <= 32; n++) {
            text_first(lang, out, sizeof out, n);
            CHECK(gfx_text_width(font, out, strlen(out), 0) <= 216);
        }
    }
}

/* --- The list --- */

static list_t list;

/* The text in pieces of `step` bytes, as the app reads a file. */
static void parse(const char *text, size_t size, size_t step)
{
    memset(&list, 0, sizeof list);
    for (size_t at = 0; at < size; at += step)
        if (!list_feed(&list, text + at, size - at < step ? size - at : step))
            break;
    list_end(&list);
}

static const char *title(int i)
{
    return list.text + list.stations[i].title;
}

static const char *source(int i)
{
    return list.text + list.stations[i].source;
}

static bool whole_utf8(const char *s)
{
    const char *end = s + strlen(s);
    for (uint32_t c; (c = gfx_utf8(&s, end));)
        if (c == 0xfffd)
            return false;
    return true;
}

/* What every list keeps to, whatever the file had in it. */
static void sound(void)
{
    CHECK(list.count <= OS_TRACKS_MAX);
    CHECK(list.used <= OS_TRACKS_TEXT);
    for (int i = 0; i < list.count; i++) {
        size_t n = strlen(source(i));
        CHECK(list.stations[i].source + n < list.used);
        CHECK(n <= OS_SOURCE_MAX && !strchr(source(i), ' '));
        CHECK(!strncmp(source(i), "http://", 7) || !strncmp(source(i), "https://", 8));
        CHECK(*title(i) && strlen(title(i)) <= TITLE_MAX);
        CHECK(list.stations[i].look < COVERS + LETTERS);
    }
    /* The system takes the list as it is. */
    static os_track_t given[OS_TRACKS_MAX];
    static player_tracks_t kept;
    for (int i = 0; i < list.count; i++)
        given[i] = (os_track_t){source(i), title(i), NULL, NULL, 0};
    CHECK(!list.count || player_tracks_copy(&kept, given, list.count));
}

static void test_list(void)
{
    parse(radio_starting, strlen(radio_starting), 4096);
    CHECK_EQ(list.count, PRESETS);
    CHECK(!list.more);
    CHECK(!strcmp(title(0), "RMF FM"));
    CHECK(!strcmp(title(1), "BBC World Service"));
    CHECK(!strcmp(source(1), "http://stream.live.vc.bbcmedia.co.uk/bbc_world_service"));
    CHECK(!strcmp(title(2), "Radio Paradise"));
    CHECK(!strcmp(title(3), "FIP"));
    CHECK(!strcmp(title(4), "Deutschlandfunk"));
    CHECK(!strcmp(title(5), "WBEZ Chicago"));
    /* Covers follow names, even when the dial order changes. */
    bool seen[COVERS] = {false};
    for (int i = 0; i < list.count; i++) {
        unsigned look = list.stations[i].look;
        CHECK(look < COVERS && !seen[look]);
        if (look < COVERS)
            seen[look] = true;
        for (int j = 0; j < i; j++)
            CHECK(strcmp(source(i), source(j)));
    }
    CHECK_EQ(radio_look("ZLOTE PRZEBOJE"), 7);
    CHECK_EQ(radio_look("Radio Nowy Swiat"), 6);
    CHECK_EQ(radio_look("radio-357"), 5);
    CHECK(radio_look("Jazz Café") >= COVERS);
    CHECK(radio_look("") >= COVERS);
    CHECK_EQ(radio_look("Radio Fala"), radio_look("RADIO FALA"));
    CHECK_EQ(radio_look("Ёлочное радио"), radio_look("ЕЛОЧНОЕ РАДИО"));
    CHECK(radio_look("Маяк") >= COVERS);
    CHECK(radio_look("Маяк") != radio_look("Европа Плюс"));

    static const char odd[] = "\xef\xbb\xbf#EXTM3U\r\n"
                              "#EXTINF:-1 tvg-name=\"A, B\" group=\"x\",Radio Fala\r\n"
                              "http://fala.example/live\r\n"
                              "\r\n"
                              "   http://bare.example:8000/stream   \n"
                              "ftp://not.example/x\n"
                              "#EXTINF:-1,Nobody\n"
                              "#EXTINF:-1,Spaces\n"
                              "https://two.example/a b\n"
                              "#EXTINF:-1,\t Tabbed\x01name \n"
                              "http://tab.example/\n"
                              "http://\n"
                              "#EXTINF:-1,No server\n"
                              "http://\n"
                              "https:///path\n"
                              "https://last.example/no-end";
    parse(odd, sizeof odd - 1, sizeof odd);
    CHECK_EQ(list.count, 4);
    CHECK(!strcmp(title(0), "Radio Fala") && !strcmp(source(0), "http://fala.example/live"));
    CHECK(!strcmp(title(1), "bare.example") &&
          !strcmp(source(1), "http://bare.example:8000/stream"));
    CHECK(!strcmp(title(2), "Tabbed name"));
    CHECK(!strcmp(title(3), "last.example"));
    sound();

    /* A line longer than any address is skipped, and a long name is cut between characters. */
    static char text[64 * 1024];
    size_t n = (size_t)snprintf(text, sizeof text, "http://long.example/%0700d\n#EXTINF:-1,", 7);
    for (int i = 0; i < 60; i++)
        n += (size_t)snprintf(text + n, sizeof text - n, "Żółć");
    n += (size_t)snprintf(text + n, sizeof text - n, "\nhttp://short.example/\n");
    parse(text, n, 100);
    CHECK_EQ(list.count, 1);
    CHECK(strlen(title(0)) <= TITLE_MAX && strlen(title(0)) > TITLE_MAX - 4);
    CHECK(whole_utf8(title(0)));

    /* More than 32, and more text than the system copies. */
    n = 0;
    for (int i = 0; i < 40; i++)
        n += (size_t)snprintf(text + n, sizeof text - n,
                              "#EXTINF:-1,Stacja %d\nhttp://s%d.example/\n", i, i);
    parse(text, n, 333);
    CHECK_EQ(list.count, 32);
    CHECK(list.more);
    CHECK(!strcmp(title(31), "Stacja 31"));
    n = 0;
    for (int i = 0; i < 32; i++)
        n += (size_t)snprintf(text + n, sizeof text - n, "http://%d.example/%0480d\n", i, i);
    parse(text, n, 1024);
    CHECK(list.count > 6 && list.count < 32);
    CHECK(list.more);
    sound();

    parse("", 0, 1);
    CHECK_EQ(list.count, 0);
    parse("#EXTM3U\n# Nothing here\n", 23, 5);
    CHECK_EQ(list.count, 0);
}

/* Random and cut off files give sound lists, the same in whatever pieces they come. */
static void test_list_random(void)
{
    static char text[FILE_MAX];
    static list_t whole;
    uint32_t seed = 12345;
    size_t length = strlen(radio_starting);
    if (!length || length > sizeof text) {
        CHECK(false);
        return;
    }
    for (int round = 0; round < 3000; round++) {
        memcpy(text, radio_starting, length);
        size_t n = length;
        int changes = round % 40;
        for (int k = 0; k < changes; k++) {
            seed = seed * 1103515245 + 12345;
            text[(seed >> 8) % n] = (char)(seed >> 20);
        }
        seed = seed * 1103515245 + 12345;
        if (round % 3 == 0)
            n = (seed >> 8) % (n + 1);
        parse(text, n, n + 1);
        sound();
        whole = list;
        seed = seed * 1103515245 + 12345;
        parse(text, n, 1 + (seed >> 8) % 200);
        CHECK(list.count == whole.count && list.used == whole.used && list.more == whole.more);
        CHECK(!memcmp(list.stations, whole.stations, sizeof list.stations));
        CHECK(!memcmp(list.text, whole.text, list.used));
    }
}

/* --- The app --- */

static radio_t *radio_memory;
static os_app_t radio; /* The app, with a look at its memory. */

static void open_radio(void *app, int64_t now)
{
    radio_memory = app;
    app_radio.open(app, now);
}

/* Nothing plays, nothing is saved, and the card has no list. */
static void fresh(const char *language)
{
    stage_close();
    stage_forget();
    stage_card_in(true);
    stage_card_space(1u << 20);
    stage_network(true);
    os_remove(RADIO_FILE);
    os_remove("/radio");
    stage_language(language);
}

static os_playing_t playing(void)
{
    os_playing_t p = {0};
    stage_playing(&p);
    return p;
}

static int tracks(void)
{
    const os_track_t *given;
    return stage_tracks(&given);
}

/* The first start writes the list once, and nothing plays until a key asks. */
static void test_first_start(void)
{
    fresh("en");
    stage_open(&radio);
    CHECK(stage_file_text(RADIO_FILE) && !strcmp(stage_file_text(RADIO_FILE), radio_starting));
    CHECK(!stage_file_text(RADIO_FILE ".new"));
    CHECK(stage_picture("dial"));

    /* A first start cut short left half a list beside the place of the file. */
    stage_close();
    os_remove(RADIO_FILE);
    stage_file(RADIO_FILE ".new", "#EXTM3U\n#EXTINF:-1,Ra");
    stage_open(&radio);
    CHECK(stage_file_text(RADIO_FILE) && !strcmp(stage_file_text(RADIO_FILE), radio_starting));
    CHECK(!stage_file_text(RADIO_FILE ".new"));
    stage_wait(3000);
    CHECK_EQ(tracks(), 0);
    unsigned drawn = stage_drawn();
    stage_wait(2000);
    CHECK_EQ(stage_drawn(), drawn);

    /* A list of one's own stays as it is, and the dial ends at both sides. */
    stage_close();
    static const char three[] = "#EXTM3U\n#EXTINF:-1,Radio Fala\nhttp://fala.example/live\n"
                                "#EXTINF:-1,Nocny Kanał\nhttp://nocny.example/live\n"
                                "#EXTINF:-1,Winyl\nhttp://winyl.example/live\n";
    stage_file(RADIO_FILE, three);
    stage_open(&radio);
    stage_press(OS_KEY_LEFT, 0);
    stage_wait(400);
    CHECK_EQ(radio_memory->sel, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(400);
    CHECK(stage_picture("few"));
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(400);
    CHECK_EQ(radio_memory->sel, 2);
    CHECK(!strcmp(stage_file_text(RADIO_FILE), three));

    /* It opens where it was, and drawing only what changed came to the same picture. */
    static uint16_t seen[GFX_W * GFX_H];
    memcpy(seen, stage_pixels(), sizeof seen);
    stage_close();
    stage_open(&radio);
    CHECK_EQ(radio_memory->sel, 2);
    CHECK(!memcmp(seen, stage_pixels(), sizeof seen));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    CHECK_EQ(tracks(), 0);
}

static void foreign_stations(const char *language)
{
    fresh(language);
    stage_open(&radio);
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(500);
    CHECK_EQ(radio_memory->sel, 1);
    CHECK(pictured("bbc", language));
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(500);
    CHECK(pictured("paradise", language));
    stage_close();
}

static void test_international(void)
{
    for (int i = 0; i < LANGUAGES; i++)
        foreign_stations(languages[i]);
    stage_open(&radio);
    CHECK_EQ(radio_memory->sel, 2);
    stage_press(OS_KEY_ENTER, 0);
    const os_track_t *given;
    CHECK_EQ(stage_tracks(&given), PRESETS);
    CHECK_EQ(playing().track, 2);
    CHECK(!strcmp(given[2].source, "http://stream.radioparadise.com/mp3-128"));
}

static void test_playing(void)
{
    fresh("pl");
    stage_open(&radio);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(tracks(), PRESETS);
    CHECK(!stage_compact());
    CHECK_EQ(playing().track, 0);
    CHECK(stage_picture("connecting-pl"));
    stage_says("Mewy - Zatoka");
    stage_wait(600);
    CHECK_EQ(playing().state, OS_PLAYING);
    CHECK(stage_picture("playing-pl"));

    /* Turning keeps the station until the dial rests, then tunes in once. */
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(80);
    CHECK(stage_picture("turning-pl"));
    stage_hold(OS_KEY_RIGHT, 700);
    CHECK_EQ(playing().track, 0);
    CHECK_EQ(playing().state, OS_PLAYING);
    int sel = radio_memory->sel;
    CHECK(sel > 3);
    stage_wait(900);
    CHECK_EQ(playing().track, 0);
    stage_wait(200);
    CHECK_EQ(playing().track, sel);
    stage_wait(600);
    CHECK_EQ(playing().state, OS_PLAYING);

    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(playing().state, OS_PAUSED);
    CHECK(stage_picture("paused-pl"));
    stage_press(' ', 0);
    stage_wait(600);
    CHECK_EQ(playing().state, OS_PLAYING);

    /* It plays on when the app is closed, and the dial stands at it next time. */
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    stage_wait(5000);
    CHECK_EQ(playing().state, OS_PLAYING);
    CHECK_EQ(playing().track, sel);
    stage_open(&radio);
    CHECK_EQ(radio_memory->sel, sel);
    CHECK(radio_memory->mine);

    /* The network goes after it played, and comes back. */
    stage_network(false);
    stage_wait(300);
    CHECK_EQ(playing().state, OS_WAITING);
    CHECK(stage_picture("lost-pl"));
    stage_network(true);
    stage_wait(3000);
    CHECK_EQ(playing().state, OS_PLAYING);
    stage_says("");
    stage_wait(300);
    CHECK(stage_picture("on-air-pl"));
}

static void test_problems(void)
{
    /* Never connected: most likely no network is known. */
    fresh("pl");
    stage_network(false);
    stage_open(&radio);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(600);
    CHECK_EQ(playing().state, OS_WAITING);
    CHECK(stage_picture("no-wifi-pl"));

    /* After ten tries the player gives up: still no network, or the station that played. */
    stage_wait(7 * 60 * 1000);
    CHECK_EQ(playing().state, OS_BROKEN);
    CHECK(stage_picture("gave-up-pl"));
    fresh("pl");
    stage_open(&radio);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(600);
    CHECK_EQ(playing().state, OS_PLAYING);
    stage_network(false);
    stage_wait(7 * 60 * 1000);
    CHECK_EQ(playing().state, OS_BROKEN);
    CHECK(stage_picture("no-connection-pl"));

    /* Without a card the starting list plays, and nothing is written. */
    fresh("en");
    stage_card_in(false);
    stage_open(&radio);
    CHECK(stage_picture("no-card"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(tracks(), PRESETS);
    stage_card_in(true);
    CHECK(!stage_file_text(RADIO_FILE));

    fresh("en");
    stage_card_space(0);
    stage_open(&radio);
    CHECK(!stage_file_text(RADIO_FILE));
    CHECK(!stage_file_text(RADIO_FILE ".new"));
    CHECK_EQ(radio_memory->list.count, PRESETS);
    CHECK(radio_memory->notice);
    CHECK(stage_picture("not-saved"));

    /* The system has no memory to play. */
    fresh("en");
    stage_open(&radio);
    radio_memory->failed = true;
    radio_memory->failed_at = 0;
    stage_press(OS_KEY_DOWN, 0);
    CHECK(stage_picture("memory"));

    fresh("en");
    stage_file(RADIO_FILE, "#EXTM3U\n# Stations go here\n");
    stage_open(&radio);
    CHECK(stage_picture("empty"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(tracks(), 0);
    stage_close();
    stage_file(RADIO_FILE, "");
    stage_open(&radio);
    CHECK(stage_picture("empty"));
    stage_close();
    stage_language("pl");
    stage_open(&radio);
    CHECK(stage_picture("empty-pl"));

    fresh("pl");
    os_make_folder("/radio");
    os_make_folder(RADIO_FILE);
    stage_open(&radio);
    CHECK(stage_picture("unreadable-pl"));
    stage_close();
    for (int i = 0; i < LANGUAGES; i++) {
        stage_language(languages[i]);
        stage_open(&radio);
        CHECK(pictured("unreadable", languages[i]));
        stage_close();
    }
    os_remove(RADIO_FILE);

    /* The card goes while a long list is read: no half of it on the dial. */
    fresh("en");
    static char big[8192];
    size_t m = (size_t)snprintf(big, sizeof big, "%s", radio_starting);
    while (m < 6000)
        m += (size_t)snprintf(big + m, sizeof big - m, "# A line to make the file longer.\n");
    stage_file(RADIO_FILE, big);
    stage_open(&radio);
    CHECK_EQ(radio_memory->list.state, LIST_READING);
    stage_card_in(false);
    stage_wait(100);
    CHECK_EQ(radio_memory->list.state, LIST_FAILED);
    CHECK_EQ(radio_memory->list.count, 0);
    stage_card_in(true);

    /* More than fit: the first 32, and covers of letters for names without a drawing. */
    fresh("en");
    static char text[4096];
    static const char *const names[] = {"Radio Fala", "Nocny Kanał", "Winyl", "Dobre Słowo",
                                        "Radio Las"};
    size_t n = 0;
    for (int i = 0; i < 40; i++)
        n += (size_t)snprintf(text + n, sizeof text - n, "#EXTINF:-1,%s\nhttp://%d.example/\n",
                              names[i % 5], i);
    stage_file(RADIO_FILE, text);
    stage_open(&radio);
    CHECK_EQ(radio_memory->list.count, 32);
    CHECK(stage_picture("first-32"));
}

/* Another app's list goes on until Enter here takes over. */
static bool other_key(void *app, const os_key_t *key, int64_t now)
{
    (void)app;
    (void)now;
    os_track_t one = {"http://other.example/live", "Elsewhere", NULL, NULL, 0x001f};
    return key->code == OS_KEY_ENTER && os_play(&one, 1, 0);
}

static void test_other_app(void)
{
    os_app_t other = app_radio;
    other.key = other_key;
    fresh("en");
    stage_open(&other);
    stage_press(OS_KEY_ENTER, 0);
    stage_close();
    stage_open(&radio);
    CHECK(!radio_memory->mine);
    CHECK_EQ(tracks(), 1);
    CHECK(stage_picture("dial")); /* The system does not say that another list plays. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(tracks(), PRESETS);
    CHECK(radio_memory->mine);
}

/* A key comes up to a frame before the picture that is on the screen: the dial goes on from where
 * it was at the moment of the key, and comes to rest. */
static void test_late_key(void)
{
    static uint16_t pixels[GFX_W * GFX_ROWS];
    gfx_surface_t s;
    gfx_surface_init(&s, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    fresh("en");
    stage_open(&radio);
    radio_t *r = radio_memory;
    int64_t t = stage_now();
    os_key_t right = {OS_KEY_RIGHT, 0, OS_PRESS};
    app_radio.key(r, &right, t);
    CHECK(app_radio.draw(r, &s, t + 200000) == t + 200000);
    app_radio.key(r, &right, t + 183200);
    CHECK(r->from > 256 && r->from < 256 + 16);
    CHECK_EQ(r->sel, 2);
    CHECK(app_radio.draw(r, &s, t + 216800) == t + 216800);
    CHECK(app_radio.draw(r, &s, t + 183200 + 260000) == OS_NEVER);
}

/* Saved values that do not fit start fresh. */
static void test_saved(void)
{
    fresh("en");
    os_save("dial", "x", 1);
    stage_open(&radio);
    CHECK_EQ(radio_memory->sel, 0);
    stage_close();
    os_save("dial", &(saved_t){1, 200, 0, 0}, sizeof(saved_t));
    stage_open(&radio);
    CHECK_EQ(radio_memory->sel, 0);
    stage_close();
    os_save("dial", &(saved_t){1, 3, 7, 0}, sizeof(saved_t));
    stage_open(&radio);
    CHECK_EQ(radio_memory->sel, 0);
    stage_close();
    os_save("dial", &(saved_t){1, 3, 1, 0}, sizeof(saved_t));
    stage_open(&radio);
    CHECK_EQ(radio_memory->sel, 3);
}

static void test_artwork(void)
{
    fresh("pl");
    stage_open(&radio);
    stage_press(OS_KEY_ENTER, 0);
    stage_says("Mewy - Zatoka");
    /* An invented sunset over waves, with no external image or connection. */
    static uint16_t art[BIG * BIG];
    for (int y = 0; y < BIG; y++) {
        for (int x = 0; x < BIG; x++) {
            int dx = x - 39, dy = y - 34;
            uint16_t c = dx * dx + dy * dy < 22 * 22 ? 0xfeb1 : 0xe9eb + (y / 3) * 32;
            for (int i = 0; i < 5; i++) {
                int w = (x + 12 * i) % 46 - 23;
                if (y >= 40 + i * 7 + w * w / 80)
                    c = (uint16_t)(0x4478 - i * 0x880);
            }
            art[y * BIG + x] = c;
        }
    }
    stage_album(0, "Mewy - Zatoka", art);
    stage_wait(600);
    CHECK(stage_picture("playing-pl"));
    stage_press('c', 0);
    CHECK(stage_picture("covers-pl"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!radio_memory->covers);
    stage_values_full(true);
    stage_press('c', 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!radio_memory->covers && radio_memory->save_failed);
    stage_press(OS_KEY_ESC, 0);
    stage_values_full(false);
    stage_press('c', 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
    CHECK(radio_memory->album);
    CHECK(stage_picture("album-pl"));
    stage_close();
    stage_open(&radio);
    stage_wait(300);
    CHECK(stage_picture("playing-pl"));
    stage_album(0, "Mewy - Zatoka", art);
    stage_wait(300);
    CHECK(stage_picture("album-pl"));
    stage_says("Mewy - Świt");
    stage_wait(300);
    CHECK(!radio_memory->album);
    CHECK(stage_pixels()[50 * GFX_W + GFX_W / 2] != art[38 * BIG + 38]);
    stage_album(1, "Mewy - Świt", art);
    stage_wait(300);
    CHECK(!radio_memory->album);
    stage_press('C', 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_album(0, "Mewy - Świt", art);
    stage_wait(300);
    CHECK(!radio_memory->covers && !radio_memory->album);

    /* A saved choice applies even on the first play after opening. Changing the
     * choice leaves the current stream alone until the next station. */
    stage_press('c', 0);
    stage_press(OS_KEY_ENTER, 0);
    os_stop();
    stage_close();
    stage_open(&radio);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(600);
    CHECK(stage_compact());
    stage_press('c', 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_compact());
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(1800);
    CHECK(!stage_compact());
}

int main(void)
{
    radio = app_radio;
    radio.open = open_radio;
    test_constants();
    test_texts();
    test_list();
    test_list_random();
    test_first_start();
    test_international();
    test_playing();
    test_problems();
    test_other_app();
    test_late_key();
    test_saved();
    test_artwork();
    TEST_END();
}
