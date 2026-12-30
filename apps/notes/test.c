#include <string.h>
#include <time.h>

#include "stage/stage.h"
#include "test.h"
#include "words.h"

extern const os_app_t app_notes;

static void day(int date, int weekday)
{
    stage_time(&(os_time_t){2026, 12, (uint8_t)date, (uint8_t)weekday, 9, 30, 0, 60});
}

/* Twelve notes from the last weeks. Today is Saturday 19 December. */
static void notes(void)
{
    static const char *const older[] = {
        "Books to read", "Recipes", "Passwords hint", "Garden", "Car",
        "Flat",          "Ideas",   "Trip to Gdańsk", "Music"};
    char path[64];
    for (int i = 0; i < 9; i++) {
        day(1 + i, (1 + i) % 7);
        snprintf(path, sizeof path, "/notes/%s.txt", older[i]);
        stage_file(path, "Something to remember\n");
    }
    day(12, 5);
    stage_file("/notes/Gift ideas.txt", "A good tea set, warm socks\nA scarf for Ola\n");
    day(15, 1);
    stage_file("/notes/Bike shop.txt", "Rear light, spare inner tube\n");
    day(19, 5);
    stage_file("/notes/Weekend.txt", "- [x] Return the library books\n- [ ] Fix the bike light\n"
                                     "- [ ] Call Ewa about Sunday");
}

static void at(int hour, int minute)
{
    stage_time(&(os_time_t){2026, 12, 19, 5, (uint8_t)hour, (uint8_t)minute, 0, 60});
}

/* Takes every note off the card, so that a part of the test starts with nothing. */
static void empty_card(void)
{
    os_entry_t entry;
    char path[300];
    os_folder_t *folder = os_folder_open("/notes");
    while (folder && os_folder_next(folder, &entry)) {
        snprintf(path, sizeof path, "/notes/%s", entry.name);
        os_remove(path);
    }
    if (folder)
        os_folder_close(folder);
}

static void keys(unsigned code, int times)
{
    for (int i = 0; i < times; i++)
        stage_press(code, 0);
}

/* The list, the editor of the picture, items, saving and renaming. */
static void everyday(void)
{
    notes();

    stage_language("pl");
    stage_open(&app_notes);
    CHECK(stage_picture("pl-list"));
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("pl-delete"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("pl-weekend"));
    stage_close();
    stage_forget();
    stage_language("en");

    stage_open(&app_notes);
    CHECK(stage_picture("list"));
    CHECK(!stage_typing());

    /* Enter after an item makes the next item. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing());
    keys(OS_KEY_DOWN, 3);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("Pack the rain cov");
    CHECK(stage_picture("weekend"));

    /* Saved two seconds after the last key, nothing before. */
    stage_wait(1500);
    CHECK(!strstr(stage_file_text("/notes/Weekend.txt"), "rain"));

    /* What was drawn row by row while typing is what a whole new picture shows. */
    stage_close();
    stage_open(&app_notes);
    CHECK(stage_picture("weekend"));
    stage_type("er");
    stage_wait(2100);
    CHECK(!strcmp(stage_file_text("/notes/Weekend.txt"),
                  "- [x] Return the library books\n- [ ] Fix the bike light\n"
                  "- [ ] Call Ewa about Sunday\n- [ ] Pack the rain cover"));
    CHECK(!stage_file_text("/notes/Weekend.new"));

    /* Enter on an empty item ends the list. Tab makes an item, ticks it, unticks it. */
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("Ask about the boat");
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_TAB, 0);
    keys(OS_KEY_UP, 2);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_TAB, 0);
    stage_wait(2100);
    CHECK(!strcmp(stage_file_text("/notes/Weekend.txt"),
                  "- [x] Return the library books\n- [ ] Fix the bike light\n"
                  "- [x] Call Ewa about Sunday\n- [ ] Pack the rain cover\n"
                  "- [x] Ask about the boat"));
    CHECK(stage_picture("ticked"));

    /* Backspace at the start of an item takes its box away, Left and Right step over it. */
    keys(OS_KEY_DOWN, 3);
    keys(OS_KEY_LEFT, 19);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_wait(2100);
    CHECK(!strcmp(stage_file_text("/notes/Weekend.txt"),
                  "- [x] Return the library books\n- [ ] Fix the bike light\n"
                  "- [x] Call Ewa about Sunday\n- [ ] Pack the rain coverAsk about the boat"));

    /* The title renames the file. Esc goes back to the list, where the note comes first. */
    keys(OS_KEY_UP, 9);
    keys(OS_KEY_RIGHT, 7);
    stage_type(" trip");
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
    CHECK(!stage_file_text("/notes/Weekend.txt"));
    CHECK(stage_file_text("/notes/Weekend trip.txt"));
    CHECK(!stage_typing());
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

/* Typing a letter in the list starts a note, and its first line is its name. */
static void new_notes(void)
{
    stage_forget();
    stage_open(&app_notes);
    stage_type("Plan: a/b? ");
    stage_press(OS_KEY_ENTER, 0);
    stage_type("Żółw ma się dobrze, a jeż jeszcze lepiej. Długa linia, która się zawija na "
               "następny wiersz i jeszcze dalej.");
    CHECK(stage_picture("new"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!strcmp(stage_file_text("/notes/Plan- a-b-.txt"),
                  "Żółw ma się dobrze, a jeż jeszcze lepiej. Długa linia, która się zawija na "
                  "następny wiersz i jeszcze dalej."));

    /* A name that exists gets a number. */
    stage_type("Gift ideas\nmore");
    stage_press(OS_KEY_ESC, 0);
    CHECK(!strcmp(stage_file_text("/notes/Gift ideas 2.txt"), "more"));
    CHECK(stage_file_text("/notes/Gift ideas.txt"));

    /* A letter typed and taken back leaves no file. */
    stage_type("x");
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_file_text("/notes/x.txt"));
    CHECK(!stage_file_text("/notes/.txt"));
    stage_close();
}

/* Up and down keep the column through wrapped rows, and a long note scrolls. */
static void moving(void)
{
    char text[2000] = "";
    for (int i = 1; i <= 30; i++) {
        char line[80];
        snprintf(line, sizeof line, "Line %d of a long note that wraps onto a second row\n", i);
        strcat(text, line);
    }
    stage_forget();
    at(11, 0);
    stage_file("/notes/Long.txt", text);
    stage_open(&app_notes);
    stage_press(OS_KEY_ENTER, 0);
    keys(OS_KEY_RIGHT, 6);
    keys(OS_KEY_DOWN, 12);
    stage_type("|");
    CHECK(stage_picture("scrolled"));
    stage_press(OS_KEY_BACKSPACE, 0);
    keys(OS_KEY_UP, 12);
    stage_type("|");
    stage_wait(2100);
    CHECK(!strncmp(stage_file_text("/notes/Long.txt"), "Line 1 |of", 10));

    /* A held key repeats: once at once, then after 350 ms every 90 ms. */
    stage_hold(OS_KEY_BACKSPACE, 800);
    stage_wait(2100);
    CHECK(!strncmp(stage_file_text("/notes/Long.txt"), "Lof a long", 10));

    /* The cursor blinks only after the keys stop, and not for ever. */
    stage_press(OS_KEY_RIGHT, 0);
    unsigned drawn = stage_drawn();
    stage_wait(900);
    CHECK(stage_drawn() == drawn);
    stage_wait(3000);
    CHECK(stage_drawn() > drawn);
    drawn = stage_drawn();
    stage_wait(20000);
    CHECK(stage_drawn() - drawn < 20);
    drawn = stage_drawn();
    stage_wait(20000);
    CHECK(stage_drawn() == drawn);
    stage_close();
}

/* Nothing typed is lost when the card goes away or fills up. */
static void failures(void)
{
    stage_forget();
    stage_open(&app_notes);
    stage_press(OS_KEY_ENTER, 0);
    stage_card_in(false);
    stage_type("Lost? ");
    stage_wait(2100);
    CHECK(stage_picture("no-card-editor"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open() && stage_typing());
    stage_card_in(true);
    stage_wait(2100);
    CHECK(!strncmp(stage_file_text("/notes/Long.txt"), "Lost? Lof a long", 16));

    stage_card_space(0);
    stage_type("More");
    stage_wait(2100);
    CHECK(stage_picture("card-full"));
    CHECK(!stage_file_text("/notes/Long.new"));
    CHECK(!strncmp(stage_file_text("/notes/Long.txt"), "Lost? Lof", 9));
    stage_card_space(1 << 20);
    stage_wait(2100);
    CHECK(!strncmp(stage_file_text("/notes/Long.txt"), "Lost? MoreLof", 13));
    stage_press(OS_KEY_ESC, 0);

    stage_card_in(false);
    stage_close();
    stage_open(&app_notes);
    CHECK(stage_picture("no-card"));
    stage_card_in(true);
    stage_wait(2100);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing());
    stage_close();
}

/* An edit after a failed save moves the next write past the old retry time. */
static void edit_during_retry(void)
{
    stage_forget();
    stage_open(&app_notes);
    stage_type("Retry\na");
    stage_card_in(false);
    stage_wait(2200);
    stage_type("b");
    stage_card_in(true);
    stage_wait(1800);
    CHECK(!stage_file_text("/notes/Retry.txt"));
    stage_wait(400);
    const char *saved = stage_file_text("/notes/Retry.txt");
    CHECK(saved && !strcmp(saved, "ab"));
    stage_close();
    os_remove("/notes/Retry.txt");
}

/* Backspace and Delete cannot turn the first paragraph into a truncated filename. */
static void title_boundary(void)
{
    stage_forget();
    empty_card();
    char body[1001];
    memset(body, 'a', sizeof body - 1);
    body[sizeof body - 1] = 0;
    stage_file("/notes/Plan.txt", body);
    stage_open(&app_notes);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(500);
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_DELETE, 0);
    stage_wait(2200);
    const char *saved = stage_file_text("/notes/Plan.txt");
    CHECK(saved && !strcmp(saved, body));
    stage_close();

    /* A rejected character at the title limit never moves the cursor. */
    stage_forget();
    stage_open(&app_notes);
    keys('a', 240);
    stage_type("b");
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_type("c\nbody");
    stage_press(OS_KEY_ESC, 0);
    char path[260];
    snprintf(path, sizeof path, "/notes/%.239sc.txt", body);
    saved = stage_file_text(path);
    CHECK(saved && !strcmp(saved, "body"));
    stage_close();
    empty_card();
}

/* A different card may have the same title, file size and modification time. */
static void another_card(void)
{
    stage_forget();
    stage_file("/notes/Plan.txt", "old");
    stage_open(&app_notes);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("new ");
    stage_card_in(false);
    stage_wait(2200);
    stage_card_in(true);
    stage_file("/notes/Plan.txt", "abc");
    stage_wait(2200);
    stage_type("more ");
    stage_wait(2200);
    const char *saved = stage_file_text("/notes/Plan.txt");
    CHECK(saved && !strcmp(saved, "abc"));
    saved = stage_file_text("/notes/Plan 2.txt");
    CHECK(saved && !strcmp(saved, "new more old"));
    CHECK(!stage_file_text("/notes/Plan 3.txt"));
    stage_close();
    empty_card();
}

/* During a retry, an interrupted swap's only copy must survive a full card. */
static void retry_swap(void)
{
    stage_forget();
    stage_file("/notes/Plan.txt", "old");
    stage_open(&app_notes);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("new ");
    CHECK(os_rename("/notes/Plan.txt", "/notes/Plan.new"));
    stage_card_space(0);
    stage_wait(2200);
    const char *saved = stage_file_text("/notes/Plan.txt");
    CHECK(saved && !strcmp(saved, "old"));
    stage_card_space(1 << 20);
    stage_wait(2200);
    saved = stage_file_text("/notes/Plan.txt");
    CHECK(saved && !strcmp(saved, "new old"));
    CHECK(!stage_file_text("/notes/Plan.new"));
    stage_close();
    empty_card();
}

/* A swap that was cut short: the new file alone is whole, next to the note it is not. */
static void repairs(void)
{
    stage_forget();
    stage_file("/notes/Half.txt", "the old text");
    stage_file("/notes/Half.new", "the new te");
    stage_file("/notes/Swapped.new", "all of the new text");
    stage_open(&app_notes);
    stage_wait(100);
    CHECK(!stage_file_text("/notes/Half.new"));
    CHECK(!strcmp(stage_file_text("/notes/Half.txt"), "the old text"));
    CHECK(!strcmp(stage_file_text("/notes/Swapped.txt"), "all of the new text"));
    CHECK(!stage_file_text("/notes/Swapped.new"));
    stage_close();
}

/* Backspace asks before deleting, with Keep chosen. */
static void deleting(void)
{
    stage_forget();
    at(12, 0);
    stage_file("/notes/Old bills.txt", "Paid");
    stage_open(&app_notes);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("delete"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
    CHECK(stage_file_text("/notes/Old bills.txt"));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_file_text("/notes/Old bills.txt"));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("delete-chosen"));
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_file_text("/notes/Old bills.txt"));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!stage_file_text("/notes/Old bills.txt"));
    stage_card_in(false);
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("not-deleted"));
    stage_card_in(true);
    stage_close();
}

/* A note over 32 KB opens to read its start. 32 KB in one paragraph still types fast. */
static void large(void)
{
    static char big[40000];
    memset(big, 'a', sizeof big - 1);
    for (size_t i = 7; i < sizeof big - 1; i += 8)
        big[i] = ' ';
    stage_forget();
    at(13, 0);
    stage_file("/notes/Huge.txt", big);
    at(13, 1);
    big[32 * 1024 - 1] = 0;
    stage_file("/notes/Full.txt", big);
    stage_open(&app_notes);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(500);
    stage_type("bc");
    CHECK(stage_picture("full-note"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(strlen(stage_file_text("/notes/Full.txt")) == 32 * 1024);

    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(500);
    CHECK(stage_picture("too-long"));
    stage_type("x");
    stage_press(OS_KEY_ESC, 0);
    CHECK(strlen(stage_file_text("/notes/Huge.txt")) == sizeof big - 1);

    /* Typing and moving up far down in one paragraph of 32 KB. */
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(500);
    keys(OS_KEY_DOWN, 400);
    stage_press(OS_KEY_BACKSPACE, 0);
    clock_t start = clock();
    for (int i = 0; i < 1000; i++)
        stage_type(i % 2 ? "b" : "\b");
    double typing = (double)(clock() - start) / CLOCKS_PER_SEC;
    start = clock();
    keys(OS_KEY_UP, 100);
    double up = (double)(clock() - start) / CLOCKS_PER_SEC;
    printf("notes: deep in 32 KB a key takes %.1f us, Up %.1f us, with drawing\n", typing * 1000,
           up * 10000);
    stage_close();
}

/* Names and contents a computer can leave on the card. */
static void nasty(void)
{
    char name[300] = "/notes/";
    for (int i = 0; i < 35; i++)
        strcat(name, "Żółw");
    strcat(name, "123.txt");
    stage_forget();
    empty_card();
    stage_time(&(os_time_t){2025, 3, 3, 0, 8, 0, 0, 60});
    stage_file("/notes/Last year.txt", "\xff\xfe broken bytes");
    stage_time(&(os_time_t){2026, 12, 14, 0, 8, 0, 0, 60});
    stage_file("/notes/Empty.txt", "");
    stage_bytes("/notes/Zero.txt", "a\0b\n", 4);
    stage_time(&(os_time_t){2026, 12, 18, 4, 8, 0, 0, 60});
    stage_file("/notes/Windows.TXT", "Line one\r\nLine two\r\n");
    at(14, 0);
    stage_file(name, "- [ ] Zażółć gęślą jaźń, bardzo długa pierwsza linia notatki");
    stage_file("/notes/._Hidden.txt", "macOS leaves these");
    stage_file("/notes/Folder/Inside.txt", "not a note");
    stage_file("/notes/photo.jpg", "not a note");
    stage_open(&app_notes);
    CHECK(stage_picture("nasty"));
    keys(OS_KEY_DOWN, 30);
    CHECK(stage_picture("nasty-end"));

    /* Zero bytes and Windows line ends survive an edit. */
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("Z");
    stage_press(OS_KEY_ESC, 0);
    CHECK(!memcmp(stage_file_text("/notes/Zero.txt"), "Za\0b\n", 6));
    keys(OS_KEY_DOWN, 2);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("X");
    stage_press(OS_KEY_ESC, 0);
    CHECK(!strcmp(stage_file_text("/notes/Windows.TXT"), "XLine one\nLine two\n"));

    /* The long name opens, and its title wraps. */
    keys(OS_KEY_DOWN, 2);
    stage_press(OS_KEY_ENTER, 0);
    keys(OS_KEY_UP, 10);
    CHECK(stage_picture("long-title"));
    stage_close();
    stage_open(&app_notes);
    CHECK(stage_picture("long-title"));
    stage_close();
    os_remove("/notes/Folder/Inside.txt");
    os_remove("/notes/Folder");
}

/* More notes than memory holds: the newest are kept and the rest counted. */
static void many(void)
{
    char path[64];
    stage_forget();
    empty_card();
    for (int i = 0; i < 1100; i++) {
        stage_time(&(os_time_t){2026, 11, (uint8_t)(1 + i / 60), 0, 8, (uint8_t)(i % 60), 0, 60});
        snprintf(path, sizeof path, "/notes/Note number %d.txt", i);
        stage_file(path, "x");
    }
    stage_open(&app_notes);
    stage_wait(1000);
    CHECK(stage_picture("many"));
    stage_close();
}

/* An older date with both śr and paź takes more bytes than its English equivalent. */
static void polish_date(void)
{
    stage_forget();
    empty_card();
    stage_language("pl");
    stage_time(&(os_time_t){2024, 10, 30, 2, 9, 30, 0, 60});
    stage_file("/notes/Środa.txt", "Żółty rower");
    day(19, 5);
    stage_open(&app_notes);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("pl-date"));
    stage_close();
    stage_language("en");
}

/* The keys that type `text` in Russian, one letter at a time. */
static void cyrillic(const char *text)
{
    for (const char *end = text + strlen(text); text < end;)
        stage_press(gfx_utf8(&text, end), 0);
}

/* The first letter in the list already follows the layout, and ; , . and / are arrows in both. */
static void russian(void)
{
    stage_forget();
    empty_card();
    stage_language("ru");
    day(12, 5);
    stage_file("/notes/Дача.txt", "Краска, щётка, гвозди, семена укропа и новый замок для калитки");
    day(19, 5);
    stage_file("/notes/Дела.txt", "- [ ] Позвонить маме");
    stage_open(&app_notes);
    CHECK(stage_typing());
    stage_press('.', 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing());
    stage_press(OS_KEY_ESC, 0);
    stage_press(0x436, 0); /* ж is Up, */
    stage_press(0x44e, 0); /* ю is Down. */
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(!stage_typing());
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_typing());
    size_t size;
    CHECK(!stage_file_bytes("/notes/Дача.txt", &size));
    CHECK(stage_file_bytes("/notes/Дела.txt", &size));
    cyrillic("Ёлкаж");
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_ENTER, 0);
    cyrillic("Щучья, №5");
    stage_press(OS_KEY_ESC, 0);
    stage_wait(3000);
    const uint8_t *bytes = stage_file_bytes("/notes/Ёлка.txt", &size);
    CHECK(bytes && size == strlen("Щучья, №5") && !memcmp(bytes, "Щучья, №5", size));
    stage_close();
    stage_language("en");
}

/* Files held open here use up what the card allows, so nothing more opens on it. */
static void hold_card(bool hold)
{
    static os_file_t *held[4];
    for (int i = 0; i < 4; i++) {
        char name[16];
        snprintf(name, sizeof name, "/held%d", i);
        if (hold) {
            stage_file(name, "x");
            held[i] = os_open(name, OS_READ);
        } else {
            os_close(held[i]);
            os_remove(name);
        }
    }
}

/* The list with nothing in it, for each reason there is. */
static void nothing_there(const char *language)
{
    os_make_folder("/notes");
    stage_language(language);
    stage_forget();
    stage_open(&app_notes);
    CHECK(pictured("empty", language));
    stage_press(OS_KEY_TAB, 0);
    CHECK(pictured("empty", language));
    stage_close();
    hold_card(true);
    stage_open(&app_notes);
    CHECK(pictured("unreadable", language));
    hold_card(false);
    stage_wait(2100);
    CHECK(pictured("empty", language));
    stage_close();
    stage_card_in(false);
    stage_open(&app_notes);
    CHECK(pictured("no-card", language));
    stage_close();
    stage_card_in(true);
    stage_language("en");
    stage_forget();
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_SAVE_CARD, OS_FONT_12_BOLD, 216, 0},
        {TEXT_SAVE_FULL, OS_FONT_12_BOLD, 216, 0},
        {TEXT_RETRY, OS_FONT_12_BOLD, 216, 0},
        {TEXT_FULL, OS_FONT_12_BOLD, 216, 0},
        {TEXT_DELETE_FAILED, OS_FONT_12_BOLD, 216, 0},
        {TEXT_INCOMPLETE, OS_FONT_12_BOLD, 216, 0},
        {TEXT_TOO_LONG, OS_FONT_12_BOLD, 216, 0},
        {TEXT_TITLE, OS_FONT_19_BOLD, 120, 0},
        {TEXT_CONFIRM, OS_FONT_15_BOLD, 216, 0},
        {TEXT_NONE, OS_FONT_17_BOLD, 132, 2},
        {TEXT_NO_CARD, OS_FONT_17_BOLD, 132, 2},
        {TEXT_UNREADABLE, OS_FONT_17_BOLD, 132, 2},
        {TEXT_START, OS_FONT_14, 132, 2},
        {TEXT_PUT_CARD, OS_FONT_14, 132, 2},
        {TEXT_AGAIN, OS_FONT_14, 132, 2},
    };
    WORDS_FIT(places);
    both_fit(TEXT_KEEP, OS_FONT_12_BOLD, TEXT_DELETE, OS_FONT_12_BOLD, 192);
}

int main(void)
{
    words();
    nothing_there("pl");
    for (int i = 0; i < LANGUAGES; i++)
        nothing_there(languages[i]);
    title_boundary();
    another_card();
    retry_swap();
    everyday();
    new_notes();
    moving();
    failures();
    edit_during_retry();
    repairs();
    deleting();
    large();
    nasty();
    polish_date();
    russian();
    many();
    stage_forget();
    TEST_END();
}
