#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "stage/stage.h"
#include "test.h"
#include "text.h"

extern const os_app_t app_files;

static void keys(unsigned code, int times)
{
    for (int i = 0; i < times; i++)
        stage_press(code, 0);
}

static void sized(const char *path, size_t size)
{
    char *data = calloc(1, size);
    stage_bytes(path, data, size);
    free(data);
}

static bool exists(const char *path)
{
    os_entry_t entry;
    return os_look(path, &entry);
}

/* The folder of the picture, and the way in and out. */
static void browsing(void)
{
    char path[64];
    for (int i = 1; i <= 6; i++) {
        snprintf(path, sizeof path, "/Holiday/Recordings/Take %d.wav", i);
        sized(path, 48000);
    }
    sized("/Holiday/beach.jpg", 2200000);
    stage_file("/Holiday/packing.md", "Swimsuit, towel, sun cream\nBooks for the ferry\n");
    sized("/Holiday/ferry.pdf", 340 * 1024);
    stage_file("/notes/Weekend.txt", "- [ ] Fix the bike light\n");
    stage_file("/Music/Album/01 Intro.mp3", "ID3");
    stage_file("/readme.txt", "Hello");

    stage_language("pl");
    stage_open(&app_files);
    stage_wait(100);
    CHECK(stage_picture("pl-root"));
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("pl-menu"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("pl-delete"));
    stage_close();
    stage_forget();
    stage_language("en");

    stage_open(&app_files);
    stage_wait(100);
    CHECK(stage_picture("root"));
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    stage_press(OS_KEY_DOWN, 0);
    CHECK(stage_picture("holiday"));

    /* Esc goes up and the place in the folder above is kept. From the card it leaves. */
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);
    CHECK(stage_picture("root"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());

    /* It opens where it was. */
    stage_open(&app_files);
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(100);
    stage_press(OS_KEY_DOWN, 0);
    stage_close();
    stage_open(&app_files);
    stage_wait(100);
    CHECK(stage_picture("holiday"));

    /* The place is kept at the top too: Music is renamed, so it was the one selected. */
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);
    stage_press(OS_KEY_DOWN, 0);
    stage_close();
    stage_open(&app_files);
    stage_wait(100);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("2\n");
    CHECK(exists("/Music2/Album"));
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(exists("/Music/Album"));
    stage_close();
}

/* A text file reads in rows, anything else says what it is. */
static void reading(void)
{
    char text[6000] = "";
    for (int i = 1; i <= 60; i++) {
        char line[100];
        snprintf(line, sizeof line, "%d. Ferry at %02d:15 from the north pier, platform %d\r\n", i,
                 i % 24, i % 5);
        strcat(text, line);
    }
    stage_file("/Holiday/timetable.txt", text);
    for (int i = 0; i < 300; i++)
        strcpy(text + i * 10, i % 7 ? "ferry pier" : "Łeba port");
    stage_file("/Holiday/line.txt", text);
    stage_forget();
    stage_open(&app_files);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    keys(OS_KEY_DOWN, 2);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("pdf"));
    stage_press(OS_KEY_ESC, 0);
    stage_type("time");
    stage_press(OS_KEY_ENTER, 0);
    keys(OS_KEY_DOWN, 40);
    CHECK(stage_picture("text"));
    stage_close();
    stage_open(&app_files);
    CHECK(stage_picture("text"));

    /* Up finds the row before, also across Windows line ends, and pages go both ways. */
    keys(OS_KEY_UP, 40);
    CHECK(stage_picture("text-top"));
    keys(OS_KEY_RIGHT, 100);
    keys(OS_KEY_LEFT, 100);
    CHECK(stage_picture("text-top"));

    /* One line longer than what is read at a time. */
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);
    stage_type("line");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("line"));
    keys(OS_KEY_DOWN, 30);
    keys(OS_KEY_UP, 30);
    CHECK(stage_picture("line"));
    stage_press(OS_KEY_ESC, 0);

    /* One row more than fits: the last one can be reached. */
    stage_file("/Holiday/six.txt", "one\ntwo\nthree\nfour\nfive\nsix\n");
    stage_close();
    stage_open(&app_files);
    stage_wait(100);
    stage_type("six");
    stage_press(OS_KEY_ENTER, 0);
    keys(OS_KEY_DOWN, 9);
    CHECK(stage_picture("last-row"));
    stage_close();
    os_remove("/Holiday/six.txt");
    os_remove("/Holiday/line.txt");
}

/* Rename, a new folder, moving and deleting. */
static void changing(void)
{
    stage_forget();
    stage_open(&app_files);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    keys(OS_KEY_DOWN, 3);
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("menu"));

    /* Nothing is overwritten by a new name, and the card's rules are said. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing());
    keys(OS_KEY_BACKSPACE, 10);
    stage_type("ferry.pdf");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing() && exists("/Holiday/packing.md"));
    keys(OS_KEY_BACKSPACE, 9);
    stage_type("Sea: day 1");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("bad-name"));
    keys(OS_KEY_BACKSPACE, 10);
    stage_type("Morze, dzień 1.md");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!stage_typing());
    CHECK(exists("/Holiday/Morze, dzień 1.md") && !exists("/Holiday/packing.md"));

    /* A new folder, and the picture goes into it. */
    stage_press(OS_KEY_TAB, 0);
    keys(OS_KEY_DOWN, 3);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("Best");
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(exists("/Holiday/Best"));
    keys(OS_KEY_DOWN, 2);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("moving"));
    keys(OS_KEY_UP, 2);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(exists("/Holiday/Best/beach.jpg") && !exists("/Holiday/beach.jpg"));

    /* A file of the same name is replaced only when Replace is chosen, not by Enter at once. */
    stage_file("/Holiday/Best/ferry.pdf", "an older ferry ticket");
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);
    keys(OS_KEY_DOWN, 2);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    keys(OS_KEY_UP, 2);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(exists("/Holiday/ferry.pdf"));
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(exists("/Holiday/ferry.pdf"));
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("replace"));
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(!exists("/Holiday/ferry.pdf"));
    os_entry_t entry;
    CHECK(os_look("/Holiday/Best/ferry.pdf", &entry) && entry.size == 340 * 1024);

    /* Backspace asks with Keep chosen, and a folder goes with what is in it. */
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("delete"));
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(200);
    CHECK(exists("/Holiday/Recordings/Take 1.wav"));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("delete-chosen"));
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(200);
    CHECK(!exists("/Holiday/Recordings") && !exists("/Holiday/Recordings/Take 1.wav"));

    /* A folder does not go into itself. */
    stage_type("best");
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("inside"));
    CHECK(exists("/Holiday/Best/beach.jpg"));
    stage_close();
}

/* Deleting a large folder goes step by step, and Esc stops it. */
static void stopping(void)
{
    char path[64];
    for (int i = 0; i < 300; i++) {
        snprintf(path, sizeof path, "/Old/Year %d/Photo %d.jpg", 2000 + i / 20, i);
        stage_file(path, "x");
    }
    stage_forget();
    stage_open(&app_files);
    stage_type("old");
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(80);
    CHECK(stage_picture("deleting"));
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);
    CHECK(stage_picture("stopped"));
    CHECK(exists("/Old") && !exists("/Old/Year 2014"));
    stage_wait(3000);
    stage_type("old");
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(80);
    stage_card_in(false);
    stage_wait(100);
    stage_card_in(true);
    CHECK(exists("/Old"));
    stage_wait(3000);
    stage_type("old");
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(3000);
    CHECK(!exists("/Old"));
    stage_close();
}

/* Left from the card shows what fills it, counted while it is shown. */
static void card(void)
{
    stage_card_space(19084083);
    stage_forget();
    stage_language("pl");
    stage_open(&app_files);
    stage_press(OS_KEY_LEFT, 0);
    stage_wait(1000);
    CHECK(stage_picture("pl-card"));
    stage_close();
    stage_language("en");
    stage_forget();
    stage_open(&app_files);
    stage_press(OS_KEY_LEFT, 0);
    stage_wait(1000);
    CHECK(stage_picture("card"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
    stage_close();
}

/* Thousands of entries, names that sort like numbers, and long names. */
static void crowds(void)
{
    char path[OS_PATH_MAX + 1] = "/Crowd/";
    for (int i = 1; i <= 2000; i++) {
        snprintf(path, sizeof path, "/Crowd/file%d.txt", i);
        stage_file(path, "");
    }
    stage_forget();
    stage_open(&app_files);
    stage_type("crowd");
    unsigned drawn = stage_drawn();
    clock_t start = clock();
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(2000);
    double took = (double)(clock() - start) / CLOCKS_PER_SEC;
    printf("files: 2000 entries take %.1f us a frame while they are read\n",
           took * 1e6 / (stage_drawn() - drawn));
    CHECK(stage_picture("crowd"));
    stage_type("file15");
    CHECK(stage_picture("jump"));
    stage_close();

    strcpy(path, "/Names/");
    for (int i = 0; i < 30; i++)
        strcat(path, "Długa nazwa ");
    path[OS_NAME_MAX + 7 - 10] = 0;
    strcat(path, "koniec.pdf");
    stage_file(path, "");
    stage_file("/Names/Źródła", "");
    stage_file("/Names/zebra", "");
    stage_file("/Names/apple10.png", "");
    stage_file("/Names/Apple2.png", "");
    stage_file("/Names/broken \xff name", "");
    stage_file("/Names/song.mp3", "");
    stage_forget();
    stage_open(&app_files);
    stage_type("na");
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(stage_picture("names"));
    keys(OS_KEY_DOWN, 3);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("long-name"));
    stage_close();
}

/* Without a card, and when it goes away. */
static void no_card(void)
{
    stage_card_in(false);
    stage_forget();
    stage_open(&app_files);
    CHECK(stage_picture("no-card"));
    stage_card_in(true);
    stage_wait(2100);
    stage_press(OS_KEY_ENTER, 0);
    stage_card_in(false);
    stage_wait(100);
    CHECK(stage_picture("pulled"));
    stage_card_in(true);
    stage_wait(4000);
    CHECK(stage_picture("crowd"));
    stage_close();
}

/* Neither the reason nor the unsigned count should disappear at the end of the strip. */
static void deletion_labels(void)
{
    static const text_t reasons[] = {TEXT_CARD_OUT, TEXT_CANNOT_CONTINUE, TEXT_STOPPED};
    static const char *const counts[] = {"4294967295", "3888888888"};
    char line[64];
    for (int l = 0; l < TEXT_LANGUAGES; l++) {
        const char *lang = text_codes[l];
        for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++) {
            text_deleted_large(lang, line, sizeof line, counts[i]);
            CHECK(strlen(line) < 32 && strstr(line, counts[i]));
            CHECK(gfx_text_width(os_font(OS_FONT_14), line, strlen(line), 0) <= GFX_W - 24);
            for (size_t j = 0; j < sizeof reasons / sizeof reasons[0]; j++) {
                text_interrupted(lang, line, sizeof line, text_in(lang, reasons[j]), counts[i]);
                CHECK(strlen(line) < 48 && strstr(line, counts[i]));
                int width = gfx_text_width(os_font(OS_FONT_12_BOLD), line, strlen(line), 0);
                CHECK(width <= GFX_W - 24);
            }
        }
    }
}

int main(void)
{
    deletion_labels();
    browsing();
    reading();
    changing();
    stopping();
    card();
    crowds();
    no_card();
    stage_forget();
    TEST_END();
}
