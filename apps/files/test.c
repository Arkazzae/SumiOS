#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "pictures_made.h"
#include "stage/stage.h"
#include "test.h"
#include "text.h"
#include "words.h"

extern const os_app_t app_files;

/* The app's own code once more, over a card that fails at a step the test chooses. The test looks
 * into its memory and draws every picture of the editor twice. */
static os_file_t *fault_open(const char *path, os_mode_t mode);
static size_t fault_read(os_file_t *file, void *data, size_t size);
static bool fault_write(os_file_t *file, const void *data, size_t size);
static bool fault_close(os_file_t *file);
static bool fault_look(const char *path, os_entry_t *entry);
static bool fault_rename(const char *from, const char *to);
static bool fault_remove(const char *path);
#define os_open   fault_open
#define os_read   fault_read
#define os_write  fault_write
#define os_close  fault_close
#define os_look   fault_look
#define os_rename fault_rename
#define os_remove fault_remove
#define app_files app_with_faults
#include "app.c"
#undef os_open
#undef os_read
#undef os_write
#undef os_close
#undef os_look
#undef os_rename
#undef os_remove
#undef app_files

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
    os_entry_t there;
    return os_look(path, &there);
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

/* A text file that is too long for the editor reads in rows, anything else says what it is. */
static void reading(void)
{
    static char long_text[80000];
    size_t n = 0;
    for (int i = 1; i <= 700; i++)
        n += (size_t)snprintf(long_text + n, sizeof long_text - n,
                              "%d. Ferry at %02d:15 from the north pier, platform %d\r\n", i, i % 24,
                              i % 5);
    stage_file("/Holiday/timetable.txt", long_text);
    n = 0;
    for (int i = 0; i < 4000; i++)
        n += (size_t)snprintf(long_text + n, sizeof long_text - n, "%s",
                              i % 7 ? "ferry pier" : "Łeba port");
    stage_file("/Holiday/line.txt", long_text);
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
    CHECK(!stage_typing());
    stage_close();
    stage_open(&app_files);
    CHECK(stage_picture("text"));

    /* Up finds the row before, also across Windows line ends, and pages go both ways. */
    keys(OS_KEY_UP, 40);
    CHECK(stage_picture("text-top"));
    keys(OS_KEY_RIGHT, 100);
    keys(OS_KEY_LEFT, 100);
    CHECK(stage_picture("text-top"));

    /* The last row can be reached. */
    keys(OS_KEY_RIGHT, 400);
    CHECK(stage_picture("last-row"));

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
    stage_close();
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
    os_entry_t there;
    CHECK(os_look("/Holiday/Best/ferry.pdf", &there) && there.size == 340 * 1024);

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
    /* Reading is said only when it takes long. */
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
    CHECK(stage_picture("reading-soon"));
    stage_wait(150);
    CHECK(stage_picture("reading"));
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);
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
                CHECK(strlen(line) < 72 && strstr(line, counts[i]));
                int width = gfx_text_width(os_font(OS_FONT_12_BOLD), line, strlen(line), 0);
                CHECK(width <= GFX_W - 24);
            }
        }
    }
}

/* --- The editor --- */

/* The call at which the card really fails, counted down, 0 for none: it is out for that call, out
 * for good, or full for that call. */
enum { OUT_ONCE, OUT, FULL_ONCE, FAULTS };
static int fault_in, fault_kind;
static bool write_failed; /* A save ends there, the rest of the text is not tried. */

/* While a save is watched, the card has the whole old text or the whole new one at every call, in
 * the only file of the folder. */
static const char *watched, *watched_old, *watched_new;
static files_t *inside; /* The app's memory. */

static bool holds_bytes(const char *path, const void *want, size_t size)
{
    size_t got = 0;
    const void *data = stage_file_bytes(path, &got);
    return data && got == size && !memcmp(data, want, size);
}

/* Counts without the card functions, which would change os_error and fail with the card out. */
static int files_in(const char *folder)
{
    int at = 0, n = 0;
    bool is_folder;
    const void *data;
    size_t size, length = strlen(folder);
    for (const char *p; (p = stage_card_next(&at, &is_folder, &data, &size));)
        n += !strncmp(p, folder, length) && p[length] == '/' && !strchr(p + length + 1, '/');
    return n;
}

static bool old_or_new(void)
{
    return files_in("/Fail") == 1 && (holds_bytes(watched, watched_old, strlen(watched_old)) ||
                                      holds_bytes(watched, watched_new, strlen(watched_new)));
}

static bool fault(void)
{
    CHECK(!watched || old_or_new());
    if (!fault_in || --fault_in)
        return false;
    if (fault_kind == FULL_ONCE)
        stage_card_space(0);
    else
        stage_card_in(false);
    return true;
}

/* After the call, with what it left in os_error. */
static void fault_over(bool faulty)
{
    if (faulty && fault_kind == FULL_ONCE)
        stage_card_space(1u << 20);
    else if (faulty && fault_kind == OUT_ONCE)
        stage_card_in(true);
    CHECK(!watched || old_or_new());
}

static void heal(void)
{
    fault_in = 0;
    stage_card_in(true);
    stage_card_space(1u << 20);
}

static os_file_t *fault_open(const char *path, os_mode_t mode)
{
    bool faulty = fault();
    os_file_t *file = os_open(path, mode);
    fault_over(faulty);
    write_failed = false;
    return file;
}

static size_t fault_read(os_file_t *file, void *data, size_t size)
{
    bool faulty = fault();
    size_t got = os_read(file, data, size);
    fault_over(faulty);
    return got;
}

static bool fault_write(os_file_t *file, const void *data, size_t size)
{
    CHECK(size <= CHUNK && !write_failed);
    bool faulty = fault(), ok = os_write(file, data, size);
    fault_over(faulty);
    write_failed = !ok;
    return ok;
}

static bool fault_close(os_file_t *file)
{
    bool faulty = fault(), ok = os_close(file);
    fault_over(faulty);
    return ok;
}

static bool fault_look(const char *path, os_entry_t *found)
{
    bool faulty = fault(), ok = os_look(path, found);
    fault_over(faulty);
    return ok;
}

static bool fault_rename(const char *from, const char *to)
{
    CHECK(!watched); /* A save needs no other name. */
    bool faulty = fault(), ok = os_rename(from, to);
    fault_over(faulty);
    return ok;
}

static bool fault_remove(const char *path)
{
    CHECK(!watched);
    bool faulty = fault(), ok = os_remove(path);
    fault_over(faulty);
    return ok;
}

static void replacing(void)
{
    static files_t f;
    const char *from = "/Take/a.txt", *to = "/Keep/a.txt", *backup = "/Keep/SUMI1.BAK";
    heal();
    stage_file(from, "new");
    stage_file(to, "old");
    stage_file("/Keep/SUMI0.BAK", "other");
    strcpy(f.carry, from);
    strcpy(f.path, "/take");
    f.carrying = true;
    put_down(&f, 0);
    CHECK(!f.carrying && holds_bytes(from, "new", 3));
    strcpy(f.path, "/Keep");

    /* A file can become busy after the question is shown. Neither one may vanish. */
    for (int i = 0; i < 2; i++) {
        f.carrying = true;
        put_down(&f, 0);
        CHECK(f.screen == ASK && f.action == REPLACE);
        os_file_t *busy = os_open(i ? from : to, OS_APPEND);
        CHECK(busy);
        answer(&f, 0);
        CHECK(f.carrying && holds_bytes(from, "new", 3) && holds_bytes(to, "old", 3));
        CHECK(!exists(backup));
        CHECK(os_close(busy));
    }

    put_down(&f, 0);
    stage_file(to, "changed");
    answer(&f, 0);
    CHECK(f.carrying && holds_bytes(to, "changed", 7));
    put_down(&f, 0);
    os_remove(to);
    answer(&f, 0);
    CHECK(f.carrying && !exists(to) && holds_bytes(from, "new", 3));

    /* Interrupt every card call, including the move and the cleanup. A card that
     * stays out may prevent the rollback, but the old bytes must still be there. */
    for (int kind = OUT_ONCE; kind <= OUT; kind++) {
        for (int step = 1;; step++) {
            stage_file(from, "new");
            stage_file(to, "old");
            f.carrying = true;
            put_down(&f, 0);
            CHECK(f.screen == ASK && f.action == REPLACE);
            fault_kind = kind;
            fault_in = step;
            answer(&f, 0);
            bool done = fault_in != 0;
            heal();
            CHECK(holds_bytes("/Keep/SUMI0.BAK", "other", 5));
            if (f.carrying) {
                CHECK(holds_bytes(from, "new", 3));
                CHECK(holds_bytes(to, "old", 3) || (kind == OUT && holds_bytes(backup, "old", 3)));
            } else {
                CHECK(!exists(from) && holds_bytes(to, "new", 3));
                CHECK(!exists(backup) || holds_bytes(backup, "old", 3));
            }
            if (done) {
                CHECK(!f.carrying && !exists(backup));
                break;
            }
            os_remove(backup);
        }
    }
    os_remove(to);
    os_remove("/Keep/SUMI0.BAK");
    os_remove("/Keep");
    os_remove("/Take");
}

/* Every picture of the editor equals one that is drawn from nothing. */
static int64_t draw_twice(void *app, gfx_surface_t *s, int64_t now)
{
    static files_t copy;
    static _Alignas(16) uint16_t pixels[GFX_W * GFX_ROWS];
    gfx_surface_t fresh;
    int64_t next = draw(app, s, now);
    inside = app;
    if (inside->screen < LOAD)
        return next;
    copy = *inside;
    copy.full = true;
    memset(pixels, 0xA5, sizeof pixels);
    gfx_surface_init(&fresh, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    draw_editor(&copy, &fresh, now);
    CHECK(!memcmp(pixels, s->pixels, GFX_W * GFX_H * sizeof *pixels));
    return next;
}

static const os_app_t app_checked = {SUMIOS_API, sizeof(files_t), open, close, key, draw_twice};

static size_t text_in_editor(char *out)
{
    const editor_t *e = &inside->edit;
    uint16_t n = length(e);
    for (uint16_t i = 0; i < n; i++)
        out[i] = at(e, i);
    return n;
}

/* Opens a file as a person does: into the folder, letters of the name, Enter. */
static void edit_file(const char *folder, const char *name)
{
    stage_forget();
    stage_open(&app_checked);
    stage_wait(100);
    stage_type(folder);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(1100); /* Letters typed sooner would go on with the word. */
    stage_type(name);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
}

static void ctrl(char c)
{
    stage_press((unsigned)c, OS_CTRL);
}

/* The keys of the Russian layout. */
static files_t *opened;

static void open_looked_at(void *app, int64_t now)
{
    opened = app;
    open(app, now);
}

static const os_app_t app_looked_at = {SUMIOS_API, sizeof(files_t), open_looked_at, close, key,
                                       draw};

static void type_cyrillic(const char *text)
{
    const char *end = text + strlen(text);
    for (uint32_t c; (c = gfx_utf8(&text, end));)
        stage_press(c, 0);
}

/* Names in Cyrillic: their order, typing and deleting them, and looking for them. */
static void cyrillic(void)
{
    static const char *const order[] = {"file.txt", "абрикос.txt", "Борщ.txt", "еда.txt",
                                        "Ёж.txt",   "Жук.txt",     "яблоко.txt"};
    enum { NAMES = sizeof order / sizeof *order };
    static const uint8_t made[NAMES] = {6, 4, 2, 5, 0, 3, 1};
    char path[64];
    for (int i = 0; i < NAMES; i++) {
        snprintf(path, sizeof path, "/Ru/%s", order[made[i]]);
        stage_file(path, "Привет, ёжик");
    }
    stage_language("ru");
    stage_forget();
    stage_open(&app_looked_at);
    stage_wait(100);
    stage_type("ru\n");
    stage_wait(1100);
    /* Each file gets a letter at its place in the list. */
    for (int i = 0; i < NAMES; i++) {
        stage_press(OS_KEY_ENTER, 0);
        stage_wait(300);
        CHECK(stage_typing());
        snprintf(path, sizeof path, "%d", i);
        stage_type(path);
        ctrl('s');
        stage_wait(300);
        stage_press(OS_KEY_ESC, 0);
        stage_wait(1100);
        snprintf(path, sizeof path, "/Ru/%s", order[i]);
        CHECK_EQ(stage_file_text(path)[0], '0' + i);
        stage_press(OS_KEY_DOWN, 0);
    }
    /* Typed letters go to a name whatever its case, and ё is е. */
    type_cyrillic("ЕЖ");
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(300);
    /* Backspace takes a whole letter, and the search does not look at the case. */
    ctrl('f');
    type_cyrillic("ЕЖИ");
    stage_press(OS_KEY_ESC, 0);
    type_cyrillic("Йцы");
    stage_press(OS_KEY_BACKSPACE, 0);
    ctrl('s');
    stage_wait(300);
    CHECK(!strcmp(stage_file_text("/Ru/Ёж.txt"), "4Привет, Йцёжик"));
    stage_press(OS_KEY_ESC, 0);
    stage_wait(1100);
    stage_press(OS_KEY_DOWN, 0); /* From Ёж to Жук. */
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    keys(OS_KEY_BACKSPACE, 6);
    type_cyrillic("ище");
    stage_press(OS_KEY_LEFT, 0);
    type_cyrillic("Щ");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(exists("/Ru/ЖищЩе") && !exists("/Ru/Жук.txt"));

    /* In the list both layouts have letters and the four arrows. */
    const files_t *f = opened;
    stage_wait(1100);
    CHECK(stage_typing());
    keys(0x436, 9); /* ж is Up. */
    CHECK_EQ(f->selected, 0);
    stage_press(0x44e, 0); /* ю is Down. */
    CHECK_EQ(f->selected, 1);
    stage_press(0x42e, OS_SHIFT);
    CHECK_EQ(f->selected, 2);
    stage_press('.', OS_CYRILLIC); /* The key of Right. */
    stage_wait(300);
    CHECK_EQ(f->screen, EDIT);
    stage_press(OS_KEY_ESC, 0);
    stage_wait(1100);
    stage_press(0x431, 0); /* б is Left, */
    CHECK(!strcmp(f->path, "/"));
    stage_wait(1100);
    type_cyrillic("ru");
    stage_press('/', 0);
    CHECK(!strcmp(f->path, "/Ru"));
    stage_wait(1100);
    keys(';', 9);
    stage_press('.', 0); /* Down in Latin. */
    CHECK_EQ(f->selected, 1);
    type_cyrillic("аб"); /* and a letter in the middle of a name. */
    CHECK_EQ(f->selected, 1);
    CHECK(!strcmp(f->path, "/Ru"));
    stage_press(0x44e, 0); /* No name goes on with it: Down. */
    CHECK_EQ(f->selected, 2);
    stage_press(OS_KEY_BACKSPACE, 0); /* A question takes plain arrows. */
    CHECK_EQ(f->screen, ASK);
    CHECK(!stage_typing());
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_typing());
    stage_press(OS_KEY_TAB, 0);
    CHECK(!stage_typing());
    stage_press(OS_KEY_ESC, 0);
    stage_close();
    stage_language("pl");
    stage_open(&app_files);
    stage_wait(300);
    CHECK(!stage_typing());
    stage_close();
    stage_language("en");
}

static const char trip_en[] =
    "# Trip to Hel\n\nFerry at 9:40 from Gdańsk, the pier by the Green Gate. Ewa buys the "
    "tickets.\n\n- jacket and cap\n- flask\n- charger for the Cardputer\n\nBack on the last ferry "
    "at 18:15.";
static const char trip_pl[] =
    "# Rejs do Helu\n\nProm o 9:40 z Gdańska, molo przy Zielonej Bramie. Bilety kupuje Ewa.\n\n"
    "- kurtka i czapka\n- termos\n- ładowarka do Cardputera\n\nPowrót ostatnim promem o 18:15.";
static const char stations[] =
    "#EXTM3U\n#EXTINF:-1,Radio Fala\nhttps://fala.example/live.mp3\n#EXTINF:-1,Nocny Kanał\n"
    "https://nocny.example/128.mp3\n#EXTINF:-1,Trójmiasto\nhttps://trojmiasto.example/radio\n";

/* Every state of the design. */
static void editor_pictures(void)
{
    static char table[212 * 1024];
    size_t n = 0;
    stage_file("/Edit/trip.md", trip_en);
    stage_file("/Edit/rejs.md", trip_pl);
    stage_file("/Edit/stations.m3u", stations);
    n = (size_t)snprintf(table, sizeof table, "date;temp;humidity\n");
    for (int i = 0; n + 32 < sizeof table; i++)
        n += (size_t)snprintf(table + n, sizeof table - n, "12-%02d %02d:00;%d.%d;%d\n",
                              1 + i / 4 % 30, i % 4 * 6, i % 9, i % 10, 70 + i * 7 % 23);
    memset(table + n, '-', sizeof table - n);
    stage_bytes("/Edit/measured.csv", table, sizeof table);

    edit_file("edit", "trip");
    CHECK(stage_typing());
    CHECK(stage_picture("edit-start"));
    keys(OS_KEY_DOWN, 7);
    CHECK(stage_picture("edit-prose"));
    keys(OS_KEY_RIGHT, 7);
    stage_type(" of tea");
    CHECK(stage_picture("edit-unsaved"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("edit-question"));
    CHECK(!stage_typing());
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("edit-discard"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("edit-unsaved"));
    CHECK(stage_typing());
    stage_card_space(0);
    ctrl('s');
    CHECK(stage_picture("edit-full-card"));
    CHECK(!strcmp(stage_file_text("/Edit/trip.md"), trip_en));
    stage_press('x', 0);
    CHECK(stage_picture("edit-unsaved"));
    stage_card_space(1 << 20);
    stage_card_in(false);
    ctrl('s');
    CHECK(stage_picture("edit-card-out"));
    stage_card_in(true);
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("edit-unsaved"));
    ctrl('s');
    CHECK(stage_picture("edit-saved"));
    stage_wait(1300);
    CHECK(strstr(stage_file_text("/Edit/trip.md"), "- flask of tea\n"));
    stage_close();

    edit_file("edit", "stat");
    keys(OS_KEY_DOWN, 4);
    CHECK(stage_picture("edit-code"));
    ctrl('f');
    CHECK(stage_picture("edit-search"));
    stage_type("nocny");
    CHECK(stage_picture("edit-found"));
    stage_press(OS_KEY_DOWN, 0);
    CHECK(stage_picture("edit-found-next"));
    stage_type("x");
    CHECK(stage_picture("edit-found-none"));
    stage_close();

    edit_file("edit", "meas");
    CHECK(stage_picture("edit-read-only"));
    CHECK(!stage_typing());
    stage_type("abc\n");
    CHECK(holds_bytes("/Edit/measured.csv", table, sizeof table));
    stage_close();

    stage_language("pl");
    edit_file("edit", "rejs");
    keys(OS_KEY_DOWN, 7);
    stage_type("ą");
    CHECK(stage_picture("pl-edit-unsaved"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("pl-edit-question"));
    stage_press(OS_KEY_ESC, 0);
    stage_card_space(0);
    ctrl('s');
    CHECK(stage_picture("pl-edit-full-card"));
    stage_card_space(1 << 20);
    stage_press(OS_KEY_ESC, 0);
    ctrl('z');
    stage_press(OS_KEY_ESC, 0);
    stage_wait(1100);
    CHECK(!stage_typing());
    stage_type("meas");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("pl-edit-read-only"));
    stage_press(OS_KEY_ESC, 0);
    stage_wait(1100);
    stage_type("stat");
    stage_press(OS_KEY_ENTER, 0);
    ctrl('f');
    stage_type("NOCNY");
    CHECK(stage_picture("pl-edit-found"));
    stage_press(OS_KEY_ESC, 0);
    ctrl('s');
    CHECK(stage_picture("pl-edit-saved"));
    stage_close();
    stage_language("en");
    CHECK(!strcmp(stage_file_text("/Edit/stations.m3u"), stations));
    CHECK(!strcmp(stage_file_text("/Edit/rejs.md"), trip_pl));
}

/* Opens and saves `size` bytes as they are, then with one letter at the start and at the end. */
static void same_bytes(const char *data, size_t size)
{
    static char want[TEXT_MAX + 8];
    size_t head = size >= 3 && !memcmp(data, "\xEF\xBB\xBF", 3) ? 3 : 0;
    stage_bytes("/Bytes/file.txt", data, size);
    edit_file("bytes", "file");
    CHECK(inside->screen == EDIT);
    ctrl('s');
    stage_wait(300);
    CHECK(inside->screen == EDIT && holds_bytes("/Bytes/file.txt", data, size));
    if (size < TEXT_MAX) {
        memcpy(want, data, head);
        want[head] = 'q';
        memcpy(want + head + 1, data + head, size - head);
        stage_type("q");
        ctrl('s');
        stage_wait(300);
        CHECK(holds_bytes("/Bytes/file.txt", want, size + 1));
        stage_press(OS_KEY_BACKSPACE, 0);
        memcpy(want, data, size);
        want[size] = 'z';
        keys(OS_KEY_RIGHT, size < 200 ? 200 : 0);
        if (size < 200) {
            stage_type("z");
            ctrl('s');
            stage_wait(300);
            CHECK(holds_bytes("/Bytes/file.txt", want, size + 1));
        }
    }
    CHECK_EQ(files_in("/Bytes"), 1);
    stage_close();
}

/* Not text in UTF-8, or too long: it opens in the viewer and no key changes it. */
static void only_read(const char *data, size_t size)
{
    static const unsigned pressed[] = {'x', OS_KEY_ENTER, OS_KEY_BACKSPACE, OS_KEY_DELETE,
                                       OS_KEY_TAB, OS_KEY_DOWN, OS_KEY_UP, OS_KEY_RIGHT};
    stage_bytes("/Bytes/file.txt", data, size);
    edit_file("bytes", "file");
    CHECK(inside->screen == VIEW && !stage_typing());
    for (size_t i = 0; i < sizeof pressed / sizeof *pressed; i++)
        stage_press(pressed[i], 0);
    ctrl('s');
    ctrl('z');
    CHECK(inside->screen == VIEW);
    stage_close();
    CHECK(holds_bytes("/Bytes/file.txt", data, size));
    CHECK_EQ(files_in("/Bytes"), 1);

    /* It opens there again, and Esc finds the folder. */
    stage_open(&app_checked);
    stage_wait(300);
    CHECK(inside->screen == VIEW);
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);
    CHECK(inside->screen == BROWSE && inside->listed && inside->count == 1);
    stage_close();
}

static void editor_bytes(void)
{
    static char big[TEXT_MAX + 1];
#define BYTES(literal) literal, sizeof literal - 1
    same_bytes(BYTES("one\ntwo\n"));
    same_bytes(BYTES("one\r\ntwo\r\n"));
    same_bytes(BYTES("one\r\ntwo\nthree\r\n\n\r\nfour\rfive\r\r\n"));
    same_bytes(BYTES("no last line end"));
    same_bytes(BYTES("\xEF\xBB\xBF# mark\r\nand text"));
    same_bytes(BYTES("\xEF\xBB\xBF"));
    same_bytes(BYTES("\ta\tb\t\tc\n\t\n"));
    same_bytes(BYTES("za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87 \xF0\x9F\x98\x80 \xEF\xBF\xBD\x01\x7F"));
    same_bytes(BYTES("\xF4\x8F\xBF\xBF\xEE\x80\x80\xED\x9F\xBF\xE0\xA0\x80\xF0\x90\x80\x80\xC2\x80"));
    same_bytes(BYTES(""));
    same_bytes(BYTES("\n"));
    same_bytes(BYTES("\r\n"));

    static const struct {
        const char *data;
        size_t size;
    } broken[] = {
        {BYTES("a\xFF" "b")},      {BYTES("a\x80" "b")},      {BYTES("\xC5" "a")},
        {BYTES("cut \xC5")},       {BYTES("cut \xE2\x82")},   {BYTES("cut \xF0\x9F\x98")},
        {BYTES("\xC0\xAF")},       {BYTES("\xC1\xBF")},       {BYTES("\xE0\x9F\xBF")},
        {BYTES("\xF0\x8F\xBF\xBF")}, {BYTES("\xED\xA0\x80")}, {BYTES("\xED\xBF\xBF")},
        {BYTES("\xF4\x90\x80\x80")}, {BYTES("\xF5\x80\x80\x80")}, {BYTES("zero \0 byte")},
        {BYTES("\xE2\x28\xA1")},
    };
    for (size_t i = 0; i < sizeof broken / sizeof *broken; i++)
        only_read(broken[i].data, broken[i].size);

    /* Across the border of two parts a character is whole or broken as anywhere else. */
    for (int before_it = 1; before_it <= 3; before_it++) {
        memset(big, 'a', sizeof big);
        memcpy(big + CHUNK - before_it, "\xF0\x9F\x98\x80", 4);
        same_bytes(big, 2 * CHUNK);
        big[CHUNK - before_it + 3] = 'a';
        only_read(big, 2 * CHUNK);
        big[CHUNK - before_it] = (char)0xF4; /* F4 9F is above U+10FFFF. */
        big[CHUNK - before_it + 3] = (char)0x80;
        only_read(big, 2 * CHUNK);
    }
    memset(big, 'a', sizeof big);
    big[TEXT_MAX - 1] = (char)0xC5; /* The last character is cut off by the end. */
    only_read(big, TEXT_MAX);
    big[TEXT_MAX - 1] = 0;
    only_read(big, TEXT_MAX);

    /* Exactly 32 KB can be edited but not grow. One byte more cannot be edited. */
    for (int i = 0; i < TEXT_MAX + 1; i++)
        big[i] = i % 40 == 39 ? '\n' : (char)('a' + i % 26);
    same_bytes(big, TEXT_MAX);
    only_read(big, TEXT_MAX + 1);
    stage_bytes("/Bytes/file.txt", big, TEXT_MAX);
    edit_file("bytes", "file");
    stage_type("x");
    CHECK(!unsaved_text(&inside->edit) && length(&inside->edit) == TEXT_MAX);
    CHECK(stage_picture("edit-too-long"));
    stage_press(OS_KEY_DELETE, 0);
    stage_type("xy");
    ctrl('s');
    stage_wait(300);
    big[0] = 'x';
    CHECK(holds_bytes("/Bytes/file.txt", big, TEXT_MAX));
    stage_close();

    /* Enter ends a line as the first line of the file does. */
    stage_file("/Bytes/file.txt", "one\r\ntwo\n");
    edit_file("bytes", "file");
    stage_press(OS_KEY_ENTER, 0);
    ctrl('s');
    CHECK(!strcmp(stage_file_text("/Bytes/file.txt"), "\r\none\r\ntwo\n"));
    /* The cursor steps over \r\n at once, and it goes at once. */
    stage_press(OS_KEY_BACKSPACE, 0);
    keys(OS_KEY_RIGHT, 4);
    stage_type("2");
    keys(OS_KEY_LEFT, 1);
    stage_press(OS_KEY_BACKSPACE, 0);
    ctrl('s');
    CHECK(!strcmp(stage_file_text("/Bytes/file.txt"), "one2two\n"));
    stage_close();

    /* A \r alone that comes to stand before \n: no letter goes between them. */
    stage_file("/Bytes/file.txt", "a\rb\nc");
    edit_file("bytes", "file");
    keys(OS_KEY_RIGHT, 2);
    stage_press(OS_KEY_DELETE, 0);
    stage_type("x");
    ctrl('s');
    CHECK(!strcmp(stage_file_text("/Bytes/file.txt"), "ax\r\nc"));
    ctrl('z');
    ctrl('z');
    ctrl('s');
    CHECK(!strcmp(stage_file_text("/Bytes/file.txt"), "a\rb\nc"));
    stage_close();
    os_remove("/Bytes/file.txt");
}

/* The text in the editor is `want` and is not saved. */
static bool still_there(const char *want)
{
    static char got[TEXT_MAX];
    size_t n = text_in_editor(got);
    return n == strlen(want) && !memcmp(got, want, n) && unsaved_text(&inside->edit);
}

/* Whatever fails while saving, the text stays, and one whole version is on the card. */
static void editor_failures(void)
{
    static char old_text[10001], new_text[10003];
    for (int i = 0; i < 10000; i++)
        old_text[i] = i % 30 == 29 ? '\n' : (char)('a' + i % 26);
    snprintf(new_text, sizeof new_text, "Hi%s", old_text);
    int steps = 0;
    for (int kind = 0; kind < FAULTS; kind++) {
        for (int step_no = 1;; step_no++) {
            stage_file("/Fail/a.txt", old_text);
            edit_file("fail", "a");
            stage_type("Hi");
            watched_old = old_text;
            watched_new = new_text;
            watched = "/Fail/a.txt";
            fault_in = step_no;
            fault_kind = kind;
            ctrl('s');
            stage_wait(300);
            CHECK(old_or_new());
            watched = NULL;
            bool reached = fault_in == 0, failed = inside->screen == PROBLEM;
            CHECK(!strcmp(stage_file_text("/Fail/a.txt"), failed ? old_text : new_text));
            CHECK(failed ? still_there(new_text) : inside->screen == EDIT &&
                                                       !unsaved_text(&inside->edit));
            /* A full card does not stop os_open and os_close. */
            CHECK(!reached || failed || kind == FULL_ONCE);
            CHECK(!failed || inside->edit.problem == (kind == FULL_ONCE ? OS_FULL : OS_NO_CARD));
            heal();
            if (failed) {
                stage_press(OS_KEY_ESC, 0);
                CHECK(inside->screen == EDIT && still_there(new_text));
                ctrl('s');
                stage_wait(300);
            }
            CHECK(!strcmp(stage_file_text("/Fail/a.txt"), new_text));
            stage_close();
            CHECK_EQ(files_in("/Fail"), 1);
            steps += reached;
            if (!reached)
                break;
        }
    }
    CHECK_EQ(steps, FAULTS * 6); /* os_open, four times os_write, os_close. */

    /* A read that fails must not leave half a text that could be saved. */
    for (int step_no = 1; step_no <= 6; step_no++) {
        stage_file("/Fail/a.txt", old_text);
        stage_forget();
        stage_open(&app_checked);
        stage_type("fail\n");
        stage_wait(1100);
        heal();
        fault_kind = OUT_ONCE;
        fault_in = step_no;
        stage_press(OS_KEY_ENTER, 0);
        stage_wait(200);
        CHECK(inside->screen != EDIT || length(&inside->edit) == strlen(old_text));
        heal();
        stage_close();
        CHECK(!strcmp(stage_file_text("/Fail/a.txt"), old_text));
    }

    /* The card runs full in the middle. Nothing is left behind, and a key goes back to the text. */
    stage_file("/Fail/a.txt", old_text);
    edit_file("fail", "a");
    stage_type("Hi");
    stage_card_space(5);
    ctrl('s');
    stage_wait(300);
    CHECK(inside->screen == PROBLEM && inside->edit.problem == OS_FULL && still_there(new_text));
    CHECK(!strcmp(stage_file_text("/Fail/a.txt"), old_text));
    CHECK_EQ(files_in("/Fail"), 1);
    stage_press('q', 0);
    CHECK(inside->screen == EDIT && still_there(new_text)); /* The key is not typed. */

    /* The card goes in the middle. */
    stage_card_space(1 << 20);
    ctrl('s');
    CHECK(inside->edit.saving);
    stage_card_in(false);
    stage_wait(300);
    CHECK(inside->screen == PROBLEM && inside->edit.problem == OS_NO_CARD);
    stage_card_in(true);
    CHECK(!strcmp(stage_file_text("/Fail/a.txt"), old_text));
    stage_press(OS_KEY_ESC, 0);

    /* A letter while it saves is in the text and not in the file. */
    ctrl('s');
    CHECK(inside->edit.saving);
    stage_type("!");
    CHECK(unsaved_text(&inside->edit) && inside->edit.gap == 3);
    CHECK(!strcmp(stage_file_text("/Fail/a.txt"), new_text));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_close();

    /* The app closes in the middle of a save that cannot end: the old text stays whole. */
    stage_file("/Fail/a.txt", old_text);
    edit_file("fail", "a");
    stage_type("Hi");
    ctrl('s');
    CHECK(inside->edit.saving && inside->edit.done);
    stage_card_space(0);
    stage_close();
    stage_card_space(1u << 20);
    CHECK(!strcmp(stage_file_text("/Fail/a.txt"), old_text));
    CHECK_EQ(files_in("/Fail"), 1);

    edit_file("fail", "a");
    stage_type("Hi");
    ctrl('s');
    stage_wait(300);
    CHECK(!strcmp(stage_file_text("/Fail/a.txt"), new_text));

    /* close() cannot ask: it saves, from the text, from the question and after a failure. */
    for (int from = 0; from < 3; from++) {
        stage_type("+");
        if (from == 1)
            stage_press(OS_KEY_ESC, 0);
        if (from == 2) {
            stage_card_in(false);
            ctrl('s');
            CHECK(inside->screen == PROBLEM);
            stage_card_in(true);
        }
        stage_close();
        const char *now_there = stage_file_text("/Fail/a.txt");
        CHECK(!strncmp(now_there, "Hi+++", (size_t)from + 3) && now_there[from + 3] != '+');
        stage_open(&app_checked);
        stage_wait(300);
        CHECK(inside->screen == EDIT && inside->edit.gap == from + 3);
    }
    /* And in the middle of a save. */
    stage_type("?");
    ctrl('s');
    CHECK(inside->edit.saving);
    stage_close();
    CHECK(!strncmp(stage_file_text("/Fail/a.txt"), "Hi+++?", 6));
    CHECK(!strcmp(stage_file_text("/Fail/a.txt") + 6, old_text));
    CHECK_EQ(files_in("/Fail"), 1);

    /* The file is gone in the meantime: saving makes it again. */
    stage_open(&app_checked);
    stage_wait(300);
    os_remove("/Fail/a.txt");
    ctrl('s');
    stage_wait(300);
    CHECK(!strncmp(stage_file_text("/Fail/a.txt"), "Hi+++?", 6));
    stage_close();

    /* A name as long as a name can be. */
    char path[OS_PATH_MAX + 1] = "/Long/";
    for (int i = 0; i < 125; i++)
        strcat(path, "ż");
    strcat(path, ".txt");
    stage_file(path, "x");
    edit_file("long", "ż");
    stage_type("y");
    ctrl('s');
    CHECK(!strcmp(stage_file_text(path), "yx"));
    CHECK_EQ(files_in("/Long"), 1);
    stage_close();
}

/* Leaving with the question, where the cursor was, and keys that are held down. */
static void editor_leaving(void)
{
    stage_file("/Leave/a.txt", "first\nsecond\nthird\n");
    stage_file("/Leave/b.ini", "x=1\n");
    edit_file("leave", "a");
    keys(OS_KEY_DOWN, 1);
    stage_type("2 ");
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press(OS_KEY_ENTER, 0); /* Discard. */
    stage_wait(100);
    CHECK(inside->screen == BROWSE && !strcmp(entry(inside, inside->selected)->name, "a.txt"));
    CHECK(!stage_typing() && !strcmp(stage_file_text("/Leave/a.txt"), "first\nsecond\nthird\n"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(inside->screen == EDIT && inside->edit.gap == 8);
    stage_type("x");
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ENTER, 0); /* Save. */
    stage_wait(100);
    CHECK(inside->screen == BROWSE);
    CHECK(!strcmp(stage_file_text("/Leave/a.txt"), "first\nsexcond\nthird\n"));

    /* Another file in between, and the app closed: the cursor is where it was. */
    stage_wait(1100);
    stage_type("b");
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_close();
    stage_open(&app_checked);
    stage_wait(100);
    CHECK(inside->screen == EDIT && !strcmp(inside->select, "b.ini") && inside->edit.gap == 1);
    stage_press(OS_KEY_ESC, 0);
    stage_wait(1100);
    stage_type("a");
    stage_press(OS_KEY_ENTER, 0);
    CHECK(inside->edit.gap == 9);

    /* Undo back to what is on the card needs no question. */
    stage_type("abc");
    ctrl('z');
    CHECK(!unsaved_text(&inside->edit));
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);
    CHECK(inside->screen == BROWSE);

    /* As many steps as when it was saved, but another text: that is not saved. */
    stage_press(OS_KEY_ENTER, 0);
    stage_type("a");
    ctrl('s');
    ctrl('z');
    CHECK(unsaved_text(&inside->edit));
    stage_type("b");
    CHECK(unsaved_text(&inside->edit));
    ctrl('z');
    ctrl('s');
    CHECK(!strcmp(stage_file_text("/Leave/a.txt"), "first\nsexcond\nthird\n"));
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);

    /* The Enter that opens a file does not go on into it, nor do keys through the question. */
    stage_hold(OS_KEY_ENTER, 1000);
    CHECK(inside->screen == EDIT && !unsaved_text(&inside->edit));
    stage_type("y");
    stage_hold(OS_KEY_ESC, 1000);
    CHECK(inside->screen == UNSAVED);
    stage_press(OS_KEY_ESC, 0);
    ctrl('z');

    /* A step of undo ends with the line. Backspace and Delete in a row are one step each. */
    stage_type("one two\nthree");
    ctrl('z');
    ctrl('z');
    CHECK(unsaved_text(&inside->edit) == false);
    keys(OS_KEY_BACKSPACE, 3);
    keys(OS_KEY_DELETE, 3);
    ctrl('z');
    CHECK(unsaved_text(&inside->edit) && inside->edit.gap == 6);
    ctrl('z');
    CHECK(!unsaved_text(&inside->edit) && inside->edit.gap == 9);

    /* Down through a short line keeps the column. */
    stage_close();
    stage_file("/Leave/a.txt", "iiiiiiiiii\nii\niiiiiiiiii\n");
    edit_file("leave", "a");
    keys(OS_KEY_RIGHT, 8);
    keys(OS_KEY_DOWN, 2);
    CHECK_EQ(inside->edit.gap, 14 + 8);
    keys(OS_KEY_UP, 2);
    CHECK_EQ(inside->edit.gap, 8);
    stage_close();

    /* Case and accents make no difference to a search, and it goes around the ends. */
    stage_file("/Leave/a.txt", "Łódź lodz LODZ aaa\n");
    edit_file("leave", "a");
    ctrl('f');
    stage_type("lódz");
    CHECK(inside->edit.matches == 3 && inside->edit.match == 1);
    stage_press(OS_KEY_UP, 0);
    CHECK(inside->edit.match == 3);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_DOWN, 0);
    CHECK(inside->edit.match == 2 && inside->edit.gap == 8);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!inside->edit.finding && inside->edit.gap == 8 && !unsaved_text(&inside->edit));
    ctrl('f');
    stage_type("aa");
    CHECK(inside->edit.matches == 2);
    stage_close();

    /* Line numbers of four and five digits have their room. */
    static char lines[20001];
    memset(lines, '\n', 20000);
    memcpy(lines + 19000, "1234567890123456789012345", 25);
    stage_file("/Leave/b.ini", lines);
    edit_file("leave", "b");
    ctrl('f');
    stage_type("123");
    stage_press(OS_KEY_ESC, 0);
    keys(OS_KEY_UP, 1);
    CHECK_EQ(inside->edit.top_number, 19000 - 4); /* It was the last of five rows. */
    CHECK(stage_picture("edit-long-numbers"));
    stage_close();
}

/* --- Random keys against a plain model --- */

static char model[TEXT_MAX];
static size_t model_size, model_at;
static bool model_code;

/* The rows of the whole text, worked out from the start with nothing kept. */
static struct {
    size_t start, line_number;
} plain[TEXT_MAX];

static size_t plain_newline(size_t p)
{
    if (p < model_size && model[p] == '\n')
        return 1;
    return p + 1 < model_size && model[p] == '\r' && model[p + 1] == '\n' ? 2 : 0;
}

static size_t plain_next(size_t p)
{
    const char *q = model + p;
    gfx_utf8(&q, model + model_size);
    return (size_t)(q - model);
}

static int plain_rows(size_t head)
{
    int n = 0;
    size_t p = head, number = 0;
    for (;;) {
        os_font_t name = model_code ? OS_FONT_MONO_13
                         : p < model_size && model[p] == '#' ? OS_FONT_14_BOLD : OS_FONT_14;
        const gfx_font_t *font = os_font(name);
        int most = model_code ? 206 : 216;
        for (;;) { /* The rows of a line. */
            size_t from = p, blank = 0;
            int x = 0;
            plain[n].start = from;
            plain[n++].line_number = number;
            bool full = false;
            while (p < model_size && !plain_newline(p)) {
                size_t next = plain_next(p);
                bool gap = !model_code && (model[p] == ' ' || model[p] == '\t');
                int w = model[p] == '\t' ? 32 - x % 32
                                         : gfx_text_width(font, model + p, next - p, 0);
                if ((!gap && x + w > most) || next - from > 200) {
                    full = true;
                    break;
                }
                x += w;
                p = next;
                if (gap)
                    blank = p;
            }
            if (!full)
                break;
            p = blank ? blank : p;
        }
        size_t end = plain_newline(p);
        if (!end)
            return n;
        p += end;
        number++;
    }
}

static int plain_row_of(int rows, size_t p)
{
    int r = 0;
    while (r + 1 < rows && plain[r + 1].start <= p)
        r++;
    return r;
}

static size_t model_before(size_t p, size_t head)
{
    if (p <= head)
        return head;
    if (p >= 2 && model[p - 1] == '\n' && model[p - 2] == '\r' && p - 2 >= head)
        return p - 2;
    for (p--; (model[p] & 0xC0) == 0x80;)
        p--;
    return p;
}

static size_t model_after(size_t p)
{
    return p == model_size ? p : p + (plain_newline(p) ? plain_newline(p) : plain_next(p) - p);
}

static void model_change(size_t from, size_t to, const char *in, size_t size)
{
    memmove(model + from + size, model + to, model_size - to);
    memcpy(model + from, in, size);
    model_size += size - (to - from);
    model_at = from + size;
}

/* What Ctrl Z must bring back. */
enum { STEPS = 600 };
static struct {
    char *bytes_were;
    size_t size, at;
} steps_back[STEPS];
static int step_count;

static void keep_step(void)
{
    if (step_count == STEPS) {
        free(steps_back[0].bytes_were);
        memmove(steps_back, steps_back + 1, (STEPS - 1) * sizeof *steps_back);
        step_count--;
    }
    char *copy = malloc(model_size + 1);
    memcpy(copy, model, model_size);
    steps_back[step_count].bytes_were = copy;
    steps_back[step_count].size = model_size;
    steps_back[step_count++].at = model_at;
}

static void forget_model_steps(void)
{
    while (step_count)
        free(steps_back[--step_count].bytes_were);
}

static uint32_t dice_state = 7;

static unsigned dice(unsigned sides)
{
    dice_state = dice_state * 1664525u + 1013904223u;
    return (dice_state >> 16) % sides;
}

static bool same_as_model(void)
{
    static char got[TEXT_MAX];
    size_t n = text_in_editor(got);
    return n == model_size && !memcmp(got, model, n) && inside->edit.gap == model_at;
}

static bool random_run(const char *name, bool windows, bool marked, int presses)
{
    static const char *const pieces[] = {"a", "word ", "Zażółć ", "\t", " ", "  ", "# ", "x=1;",
                                         "supercalifragilisticexpialidocious_and_longer", "😀",
                                         "-", "\n", "\n", "\n\n", "W"};
    static const char *const typed_keys[] = {"a", "i", "W", " ", " ", "#", "ż", "Ł", ";", "/"};
    enum { NOTHING, TYPED, BACK, FORWARD } last = NOTHING;
    const char *enter = windows ? "\r\n" : "\n";
    char path[64], letters[16];
    size_t head = marked ? 3 : 0, erased_in_row = 0;
    model_size = 0;
    if (marked)
        model_change(0, 0, "\xEF\xBB\xBF", 3);
    model_change(model_size, model_size, enter, strlen(enter));
    for (int i = 0; i < 160; i++) {
        const char *piece = pieces[dice(sizeof pieces / sizeof *pieces)];
        if (*piece == '\n')
            piece = dice(5) ? enter : "\n"; /* Mixed line ends. */
        model_change(model_size, model_size, piece, strlen(piece));
    }
    model_code = !strstr(name, ".md");
    snprintf(path, sizeof path, "/Random/%s", name);
    stage_bytes(path, model, model_size);
    model_at = head;
    snprintf(letters, sizeof letters, "%.*s", (int)strcspn(name, "."), name);
    edit_file("random", letters);
    if (inside->screen != EDIT)
        return false;
    int failures = test_failures;
    for (int i = 0; i < presses; i++) {
        unsigned what = dice(100);
        size_t was = model_at, other;
        bool vertical = false;
        int way = 0;
        if (what < 40) {
            const char *t = typed_keys[dice(sizeof typed_keys / sizeof *typed_keys)];
            if (last != TYPED)
                keep_step();
            model_change(model_at, model_at, t, strlen(t));
            stage_type(t);
            last = TYPED;
        } else if (what < 44) {
            if (last != TYPED)
                keep_step();
            model_change(model_at, model_at, enter, strlen(enter));
            stage_press(OS_KEY_ENTER, 0);
            last = NOTHING;
        } else if (what < 46) {
            if (last != TYPED)
                keep_step();
            model_change(model_at, model_at, "\t", 1);
            stage_press(OS_KEY_TAB, 0);
            last = TYPED;
        } else if (what < 58) {
            other = model_before(model_at, head);
            if (other != model_at) {
                erased_in_row = last == BACK ? erased_in_row + model_at - other : model_at - other;
                if (last != BACK || erased_in_row > UNDO_JOIN) {
                    keep_step();
                    erased_in_row = model_at - other;
                }
                model_change(other, model_at, "", 0);
                last = BACK;
            }
            stage_press(OS_KEY_BACKSPACE, 0);
        } else if (what < 64) {
            other = model_after(model_at);
            if (other != model_at) {
                erased_in_row =
                    last == FORWARD ? erased_in_row + other - model_at : other - model_at;
                if (last != FORWARD || erased_in_row > UNDO_JOIN) {
                    keep_step();
                    erased_in_row = other - model_at;
                }
                model_change(model_at, other, "", 0);
                last = FORWARD;
            }
            stage_press(OS_KEY_DELETE, 0);
        } else if (what < 70) {
            model_at = model_before(model_at, head);
            stage_press(OS_KEY_LEFT, 0);
            last = NOTHING;
        } else if (what < 76) {
            model_at = model_after(model_at);
            stage_press(OS_KEY_RIGHT, 0);
            last = NOTHING;
        } else if (what < 90) {
            /* In runs, so that the text scrolls. */
            way = dice(2) ? 1 : -1;
            vertical = true;
            last = NOTHING;
        } else if (what < 96) {
            if (inside->edit.undo_used && step_count) {
                step_count--;
                memcpy(model, steps_back[step_count].bytes_were, model_size =
                                                                 steps_back[step_count].size);
                model_at = steps_back[step_count].at;
                free(steps_back[step_count].bytes_were);
            } else {
                forget_model_steps(); /* The oldest steps are forgotten, or there are none. */
                CHECK(!inside->edit.undo_used);
            }
            ctrl('z');
            last = NOTHING;
        } else if (what < 98) {
            ctrl('s');
            stage_wait(200);
            CHECK(holds_bytes(path, model, model_size) && !unsaved_text(&inside->edit));
            last = NOTHING;
        } else {
            /* A search for two letters of the text, then back to writing. */
            ctrl('f');
            stage_type("wo");
            size_t found = SIZE_MAX, only_w = SIZE_MAX;
            unsigned count = 0;
            for (size_t p = head; p < model_size; p++)
                only_w = only_w == SIZE_MAX && (model[p] | 32) == 'w' ? p : only_w;
            for (size_t p = head; p + 1 < model_size; p++) {
                bool o = (model[p + 1] | 32) == 'o' || !strncmp(model + p + 1, "ó", 2);
                if ((model[p] | 32) == 'w' && o)
                    found = count++ ? found : p;
            }
            /* Without a match the cursor stays where the first letter took it. */
            model_at = count ? found : only_w != SIZE_MAX ? only_w : model_at;
            CHECK_EQ(inside->edit.matches, count);
            stage_wait(20);
            stage_press(OS_KEY_ESC, 0);
            last = NOTHING;
        }
        if (vertical) {
            for (unsigned times = 1 + dice(12); times; times--) {
                int n = plain_rows(head), row = plain_row_of(n, was);
                stage_press(way > 0 ? OS_KEY_DOWN : OS_KEY_UP, 0);
                int to = row + way < 0 || row + way >= n ? row : row + way;
                model_at = inside->edit.gap;
                CHECK_EQ(plain_row_of(n, model_at), to);
                was = model_at;
            }
        }
        /* The rows, the first one and its line are those of the whole text. */
        int n = plain_rows(head), top = plain_row_of(n, inside->edit.top);
        int at_row = plain_row_of(n, model_at), rows_seen = model_code ? 7 : 6;
        CHECK_EQ(inside->edit.top, plain[top].start);
        CHECK_EQ(inside->edit.top_number, plain[top].line_number);
        CHECK(at_row >= top && at_row < top + rows_seen);
        CHECK(!top || top + rows_seen <= n);
        if (dice(4) == 0)
            stage_wait((int)dice(3000));
        if (!same_as_model() || test_failures > failures) {
            printf("files: key %d of %s, action %u\n", i, name, what);
            CHECK(same_as_model());
            break;
        }
    }
    stage_close();
    forget_model_steps();
    CHECK(holds_bytes(path, model, model_size));
    return test_failures == failures;
}

static void editor_random(void)
{
    static const char *const names[] = {"plain.md", "code.ini", "windows.md", "dos.ini"};
    for (int i = 0; i < 8; i++)
        if (!random_run(names[i % 4], i % 4 >= 2, i >= 4, 1500))
            break; /* 12,000 keys. */
}

/* The largest file, and the time its keys take on this computer. */
static void editor_large(void)
{
    static char big[TEXT_MAX + 1];
    static const char *const names[] = {"/Large/lines.txt", "/Large/one.json"};
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < TEXT_MAX - 200; i++)
            big[i] = !k && i % 50 == 49 ? '\n' : i % 7 == 6 ? ' ' : (char)('a' + i % 5);
        stage_file(names[k], big);
        edit_file("large", k ? "one" : "lines");
        ctrl('f');
        stage_type("e"); /* The last match is at the end of the text. */
        stage_press(OS_KEY_UP, 0);
        stage_press(OS_KEY_ESC, 0);
        CHECK(inside->edit.gap > TEXT_MAX - 300);
        clock_t start = clock();
        for (int i = 0; i < 100; i++)
            stage_type("w");
        printf("files: a letter at the end of 32 KB, %s, takes %.0f us\n", names[k],
               (double)(clock() - start) / CLOCKS_PER_SEC * 1e4);
        keys(OS_KEY_UP, 50);
        stage_close();
    }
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

/* A list with nothing in it, for each reason there is. */
static void nothing_there(const char *l)
{
    stage_language(l);
    stage_forget();
    stage_open(&app_files);
    CHECK(pictured("empty-card", l));
    os_make_folder("/Empty");
    stage_close();
    stage_open(&app_files);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(pictured("empty-folder", l));
    /* The key it names does what it says. */
    stage_press(OS_KEY_TAB, 0);
    CHECK(pictured("empty-folder-menu", l));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    /* With a file on its way the text stays above the strip, also the longest one. */
    stage_file("/beach.jpg", "x");
    stage_close();
    stage_open(&app_files);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(pictured("empty-folder-moving", l));
    stage_close();
    os_remove("/beach.jpg");
    stage_forget();
    stage_open(&app_files);
    hold_card(true);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(pictured("unreadable", l));
    hold_card(false);
    stage_press(OS_KEY_ESC, 0);
    stage_close();
    os_remove("/Empty");
    hold_card(true);
    stage_forget();
    stage_open(&app_files);
    CHECK(pictured("unreadable-card", l));
    hold_card(false);
    stage_close();
    stage_card_in(false);
    stage_open(&app_files);
    CHECK(pictured("no-card", l));
    stage_press(OS_KEY_LEFT, 0);
    CHECK(pictured("no-space", l));
    stage_close();
    stage_card_in(true);
    stage_language("en");
    stage_forget();
}

/* --- Pictures --- */

/* Puts a part of a file of tests/pictures on the card. */
static void fixture(const char *path, const char *name, int percent)
{
    static char data[128 * 1024];
    char from[64];
    snprintf(from, sizeof from, "tests/pictures/%s", name);
    FILE *in = fopen(from, "rb");
    CHECK(in);
    if (!in)
        return;
    size_t size = fread(data, 1, sizeof data, in);
    fclose(in);
    CHECK(size && size < sizeof data);
    stage_bytes(path, data, size * (size_t)percent / 100);
}

/* Decodes so little at a time, and so late, that the screen says it is waiting. */
static int64_t draw_slowly(void *app, gfx_surface_t *s, int64_t now)
{
    files_t *f = app;
    if (f->screen == SHOW && !f->show.seen) {
        f->show.work = 1;
        f->show.last = 0;
        f->show.since = now - 1000000;
    }
    return draw(app, s, now);
}

static const os_app_t app_slow = {SUMIOS_API, sizeof(files_t), open_looked_at, close, key,
                                  draw_slowly};

/* A place on the card cannot be read: at once, or as soon as something is on the screen. */
static int64_t draw_unreadable(void *app, gfx_surface_t *s, int64_t now)
{
    files_t *f = app;
    if (f->screen == SHOW) {
        f->show.result = PICTURE_LOST;
        f->show.opened = false;
    }
    return draw(app, s, now);
}

static int64_t draw_half_readable(void *app, gfx_surface_t *s, int64_t now)
{
    files_t *f = app;
    if (f->screen == SHOW && f->show.seen)
        f->show.result = PICTURE_LOST;
    return draw(app, s, now);
}

static const os_app_t app_unreadable = {SUMIOS_API, sizeof(files_t), open_looked_at, close, key,
                                        draw_unreadable};
static const os_app_t app_half_readable = {SUMIOS_API, sizeof(files_t), open_looked_at, close, key,
                                           draw_half_readable};

static bool screen_is(const uint16_t *want)
{
    return !memcmp(stage_pixels(), want, GFX_W * GFX_H * sizeof *want);
}

static void keep_screen(uint16_t *to)
{
    memcpy(to, stage_pixels(), GFX_W * GFX_H * sizeof *to);
}

/* Into the folder and onto a name, without opening it. */
static void to_picture(const os_app_t *app, const char *letters)
{
    stage_forget();
    stage_open(app);
    stage_wait(100);
    stage_type("trip");
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(1100);
    stage_type(letters);
    stage_wait(1100);
}

/* Moves a zoomed picture, and before any of it is decoded again looks for what was on the screen in
 * its new place. */
static void moves_at_once(unsigned code, int right, int down)
{
    static uint16_t before[GFX_W * GFX_H];
    int moved = 0;
    stage_wait(1000);
    keep_screen(before);
    opened->show.work = 1;
    stage_press(code, 0);
    for (int y = 0; y < GFX_H; y++)
        for (int x = 0; x < GFX_W; x++) {
            int from_x = x + right, from_y = y + down;
            if (from_x >= 0 && from_x < GFX_W && from_y >= 0 && from_y < GFX_H)
                moved += stage_pixels()[y * GFX_W + x] != before[from_y * GFX_W + from_x];
        }
    CHECK_EQ(moved, 0);
    CHECK(!screen_is(before) && opened->show.result == PICTURE_MORE);
}

static void show_pictures(void)
{
    static uint16_t first[GFX_W * GFX_H], second[GFX_W * GFX_H];
    static const uint8_t large[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0x4e,
                                    0x20, 0, 0, 0x3a, 0x98, 8, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 'I', 'D', 'A', 'T'};
    static const char webp[] = "RIFF\x20\0\0\0WEBPVP8 ", heic[] = "\0\0\0\x18" "ftypheic\0\0\0\0mif1heic";
    fixture("/Trip/1 valley.jpg", "valley.jpg", 100);
    fixture("/Trip/2 ticket.png", "ticket.png", 100);
    fixture("/Trip/10 fish.png", "fish.png", 100);
    stage_file("/Trip/._2 ticket.png", "no picture");
    stage_file("/Trip/3 notes.txt", "Between the pictures\n");
    fixture("/Trip/broken.jpg", "valley.jpg", 70);
    stage_file("/Trip/empty.jpg", "This is no picture.");
    stage_bytes("/Trip/huge.png", large, sizeof large);
    stage_bytes("/Trip/phone.heic", heic, sizeof heic - 1);
    stage_bytes("/Trip/sticker.webp", webp, sizeof webp - 1);

    /* Fitted. Keys that mean nothing there change nothing. */
    to_picture(&app_looked_at, "1 valley");
    CHECK(stage_picture("picture-list"));
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(1000);
    CHECK(opened->screen == SHOW && opened->show.result == PICTURE_DONE);
    CHECK(stage_picture("picture"));
    keep_screen(first);
    stage_type("-x");
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_LEFT, 0); /* It is the first one. */
    stage_wait(500);
    CHECK(screen_is(first) && !strcmp(opened->select, "1 valley.jpg"));

    /* Nothing is drawn while a whole picture stays. */
    unsigned drawn = stage_drawn();
    stage_wait(5000);
    CHECK(stage_drawn() == drawn);

    /* Closer, moved, up to the edges, and back. */
    stage_type("+");
    CHECK(!screen_is(first)); /* At once, coarse. */
    stage_wait(1000);
    CHECK(stage_picture("picture-zoomed"));
    stage_type("+");
    keys(OS_KEY_RIGHT, 40);
    keys(OS_KEY_UP, 40);
    stage_wait(1000);
    CHECK(opened->show.view.top == 0 && opened->show.view.left == opened->show.view.width - GFX_W);
    CHECK(!strcmp(opened->select, "1 valley.jpg"));
    keys(OS_KEY_LEFT, 6);
    keys(OS_KEY_DOWN, 4);
    stage_wait(1000);
    CHECK(stage_picture("picture-moved"));
    stage_type("++++++++++");
    stage_wait(2000);
    CHECK(opened->show.view.width <= 1920 && opened->show.result == PICTURE_DONE);
    stage_type("----------");
    stage_wait(1000);
    CHECK(screen_is(first));

    stage_type("++");
    moves_at_once(OS_KEY_RIGHT, 48, 0);
    moves_at_once(OS_KEY_DOWN, 0, 48);
    moves_at_once(OS_KEY_LEFT, -48, 0);
    moves_at_once(OS_KEY_UP, 0, -48);
    stage_type("--");

    /* Panning in small steps leaves the same pixels as going there at once. */
    stage_type("++");
    stage_wait(1000);
    keys(OS_KEY_RIGHT, 3);
    stage_wait(1000);
    keep_screen(second);
    stage_type("--");
    stage_wait(1000);
    stage_type("++");
    stage_wait(1000);
    for (int i = 0; i < 3; i++) {
        stage_press(OS_KEY_RIGHT, 0);
        stage_wait(1000);
    }
    CHECK(screen_is(second));
    stage_type("--");
    stage_wait(1000);

    /* What it is, and back to it. */
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("picture-info"));
    stage_press(OS_KEY_ESC, 0);
    stage_wait(1000);
    CHECK(opened->screen == SHOW && screen_is(first));

    /* The next ones are in the order of the list, without texts and what macOS leaves. */
    static const char *const order[] = {"2 ticket.png", "10 fish.png",  "broken.jpg",
                                        "empty.jpg",    "huge.png",     "phone.heic",
                                        "sticker.webp", "sticker.webp"};
    static const char *const looks[] = {"picture-tall",  "picture-small", "picture-broken",
                                        "picture-bad",   "picture-large", NULL,
                                        "picture-other", "picture-other"};
    for (int i = 0; i < 8; i++) {
        stage_press(OS_KEY_RIGHT, 0);
        stage_wait(1000);
        CHECK(!strcmp(opened->select, order[i]));
        CHECK(!looks[i] || stage_picture(looks[i]));
    }
    stage_press(OS_KEY_ENTER, 0); /* A size in pixels is not known here. */
    CHECK(opened->screen == INFO && !opened->info_w);
    stage_press(OS_KEY_ENTER, 0);
    stage_type("+-");
    stage_press(OS_KEY_UP, 0);
    stage_wait(100);
    CHECK(stage_picture("picture-other"));

    /* A held key turns one, as it cannot be seen how many more are meant. */
    stage_hold(OS_KEY_LEFT, 6000);
    CHECK(!strcmp(opened->select, "phone.heic"));
    for (int i = 0; i < 6; i++) {
        stage_press(OS_KEY_LEFT, 0);
        stage_wait(1000);
    }
    CHECK(!strcmp(opened->select, "1 valley.jpg") && screen_is(first));
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(1000);

    /* Esc goes to the row of the picture that was shown last. */
    stage_press(OS_KEY_ESC, 0);
    stage_wait(200);
    CHECK(opened->screen == BROWSE && selected(opened) && !strcmp(selected(opened)->name, "2 ticket.png"));
    CHECK(stage_picture("picture-back"));

    /* It is there again when the app opens. */
    stage_press(OS_KEY_ENTER, 0);
    stage_close();
    stage_open(&app_looked_at);
    stage_wait(1000);
    CHECK(opened->screen == SHOW && stage_picture("picture-tall"));

    /* The card goes: what is on the screen stays, the next one says why it cannot come. */
    stage_card_in(false);
    stage_wait(500);
    CHECK(stage_picture("picture-tall"));
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(500);
    CHECK(stage_picture("picture-no-card"));
    stage_card_in(true);
    stage_close();

    /* It goes in the middle of a picture. */
    to_picture(&app_looked_at, "1 valley");
    stage_press(OS_KEY_ENTER, 0);
    for (int i = 0; i < 100 && !opened->show.seen; i++)
        stage_wait(17);
    stage_wait(50);
    CHECK(opened->show.seen && opened->show.result == PICTURE_MORE);
    stage_card_in(false);
    stage_wait(1000);
    CHECK(stage_picture("picture-card-out"));
    stage_card_in(true);
    stage_close();

    /* A slow one says that it is opening, and then it comes. Nothing keeps Esc waiting. */
    for (int i = 0; i < TEXT_LANGUAGES; i++) {
        const char *code = text_codes[i];
        bool english = !strcmp(code, "en");
        stage_language(code);
        to_picture(&app_slow, "1 valley");
        stage_press(OS_KEY_ENTER, 0);
        CHECK(english ? stage_picture("picture-waits") : pictured("picture-waits", code));
        stage_wait(20000);
        CHECK(opened->show.result == PICTURE_DONE && screen_is(first));
        stage_press(OS_KEY_RIGHT, 0);
        stage_press(OS_KEY_ESC, 0);
        CHECK(opened->screen == BROWSE);
        stage_close();
        if (english)
            continue;
        to_picture(&app_looked_at, "empty");
        stage_press(OS_KEY_ENTER, 0);
        stage_wait(100);
        CHECK(pictured("picture-bad", code));
        stage_press(OS_KEY_RIGHT, 0);
        stage_wait(100);
        CHECK(pictured("picture-large", code));
        stage_press(OS_KEY_RIGHT, 0);
        stage_wait(100);
        CHECK(pictured("picture-other", code));
        stage_close();
    }
    stage_language("en");
    stage_forget();
}

/* The strip under a damaged picture does not move with it. */
static void strip_stays_behind(void)
{
    int left = 0;
    to_picture(&app_looked_at, "broken");
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(1000);
    stage_type("+");
    stage_wait(1000);
    CHECK(opened->show.result == PICTURE_DAMAGED && stage_pixels()[114 * GFX_W]);
    opened->show.work = 1;
    stage_press(OS_KEY_DOWN, 0);
    CHECK(opened->show.result == PICTURE_MORE);
    for (int i = (114 - 48) * GFX_W; i < (GFX_H - 48) * GFX_W; i++)
        left += stage_pixels()[i] != 0;
    CHECK_EQ(left, 0);
    stage_close();
}

/* The card is out for a while. What was open stays without one, so the picture is opened again. */
static void card_was_out(void)
{
    static uint16_t first[GFX_W * GFX_H];
    static const char *const typed[] = {"+", "-", "x"};
    static const unsigned pressed[] = {OS_KEY_UP, OS_KEY_DOWN, OS_KEY_ENTER};
    to_picture(&app_looked_at, "1 valley");
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(1000);
    CHECK(opened->show.result == PICTURE_DONE);
    keep_screen(first);

    /* Nothing was read meanwhile, and the first key is enough. */
    stage_card_in(false);
    stage_card_in(true);
    stage_type("+");
    stage_wait(1000);
    CHECK(opened->screen == SHOW && opened->show.result == PICTURE_DONE && screen_is(first));

    for (int i = 0; i < 6; i++) {
        stage_card_in(false);
        stage_type("+");
        stage_wait(500);
        CHECK(opened->show.result == PICTURE_LOST && opened->show.opened && !screen_is(first));
        stage_type("+");
        stage_wait(500);
        CHECK(opened->show.result == PICTURE_LOST && !opened->show.opened);
        CHECK(stage_picture("picture-no-card-first"));
        stage_card_in(true);
        if (i < 3)
            stage_type(typed[i]);
        else
            stage_press(pressed[i - 3], 0);
        stage_wait(1000);
        CHECK(opened->screen == SHOW && opened->show.result == PICTURE_DONE && screen_is(first));
    }

    /* The card is there, but a place on it cannot be read: opened once more, then said. */
    opened->show.result = PICTURE_LOST;
    stage_press(OS_KEY_LEFT, 0);
    stage_wait(1000);
    CHECK(opened->again && opened->show.result == PICTURE_DONE && screen_is(first));
    stage_close();
    for (int i = 0; i < 2; i++) {
        stage_language(i ? "pl" : "en");
        to_picture(&app_unreadable, "1 valley");
        stage_press(OS_KEY_ENTER, 0);
        stage_wait(1000);
        CHECK(stage_picture(i ? "picture-unreadable-pl" : "picture-unreadable"));
        stage_close();
        to_picture(&app_half_readable, "1 valley");
        stage_press(OS_KEY_ENTER, 0);
        stage_wait(1000);
        CHECK(stage_picture(i ? "picture-half-readable-pl" : "picture-half-readable"));
        stage_card_in(false);
        stage_press(OS_KEY_UP, 0);
        stage_wait(500);
        CHECK(stage_picture(i ? "picture-no-card-first-pl" : "picture-no-card-first"));
        stage_card_in(true);
        stage_close();
    }
    stage_language("en");
}

/* The card goes while a large photo with a thumbnail comes, at any moment. No key does harm then,
 * and the picture is there again when the card is. */
static void card_out_of_a_photo(void)
{
    made_t thumb = {0}, photo = {0};
    make_jpeg(&thumb, (jpeg_make_t){160, 120, 3, 2, 2, 0, NULL});
    make_jpeg(&photo, (jpeg_make_t){1600, 1200, 1, 1, 1, 0, &thumb});
    stage_bytes("/Far/photo.jpg", photo.data, photo.size);
    free(thumb.data);
    free(photo.data);
    stage_forget();
    stage_open(&app_looked_at);
    stage_wait(100);
    stage_type("far");
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(1100);
    for (int frames = 0; frames < 12; frames++) {
        stage_press(OS_KEY_ENTER, 0);
        stage_wait(17 * frames);
        CHECK(opened->screen == SHOW && opened->show.opened);
        stage_card_in(false);
        stage_wait(500);
        stage_type("+");
        stage_wait(500);
        stage_type("-");
        stage_wait(500);
        stage_type("+");
        stage_press(OS_KEY_DOWN, 0);
        stage_wait(500);
        CHECK(opened->screen == SHOW && opened->show.result != PICTURE_MORE);
        stage_card_in(true);
        stage_press(OS_KEY_ESC, 0);
        stage_wait(1100);
        CHECK(opened->screen == BROWSE);
    }
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(3000);
    CHECK(opened->screen == SHOW && opened->show.result == PICTURE_DONE);
    stage_close();
}

/* The card leaves after listing, just before the key that hands over the file. */
static void hand_over_without_card(const char *name)
{
    os_time_t before;
    CHECK(os_time(&before));
    stage_card_in(false);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(stage_is_open() && !stage_asked(NULL));
    CHECK(opened->screen == BROWSE && opened->error == OS_NO_CARD && !selected(opened));
    stage_wait(2100); /* One automatic retry without the card. */
    stage_card_in(true);
    stage_wait(2100);
    CHECK(!opened->error && selected(opened) && !strcmp(selected(opened)->name, name));
    stage_time(&before); /* Retry delays must not change later files' timestamps. */
}

static void open_in_app(void)
{
    const char *path, *id;
    stage_language("pl");
    stage_opener("epub", &(os_opener_t){.id = "reader", .name = "Czytnik"});
    stage_opener("txt", &(os_opener_t){.id = "reader", .name = "Czytnik"});
    stage_opener("mp3", &(os_opener_t){.id = "music", .name = "Muzyka", .state = OS_OPENER_OLD});
    stage_file("/Trip/a.EPUB", "a");
    stage_file("/Trip/b.txt", "b");
    stage_file("/Trip/c.mp3", "c");
    stage_open(&app_looked_at);
    stage_wait(100);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    hand_over_without_card("a.EPUB");
    stage_press(OS_KEY_ENTER, 0);
    path = stage_asked(&id);
    CHECK(!stage_is_open() && path && !strcmp(path, "/Trip/a.EPUB") && !strcmp(id, "reader"));
    stage_open(&app_looked_at);
    stage_wait(100);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(100);
    CHECK(stage_is_open() && !stage_asked(NULL));
    stage_press(OS_KEY_ESC, 0);
    stage_wait(100);
    stage_press(OS_KEY_TAB, 0);
    keys(OS_KEY_DOWN, 4);
    keys(OS_KEY_UP, 4);
    hand_over_without_card("b.txt");
    stage_press(OS_KEY_TAB, 0);
    stage_press(OS_KEY_ENTER, 0);
    path = stage_asked(&id);
    CHECK(!stage_is_open() && path && !strcmp(path, "/Trip/b.txt") && !strcmp(id, "reader"));
    stage_open(&app_looked_at);
    stage_wait(100);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_is_open() && !stage_asked(NULL));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ENTER, 0);
    hand_over_without_card("c.mp3");
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ENTER, 0);
    path = stage_asked(&id);
    CHECK(!stage_is_open() && path && !strcmp(path, "/Trip/c.mp3") && !strcmp(id, "music"));
    stage_close();
    stage_opener(NULL, NULL);
    stage_forget();
    os_remove("/Trip/a.EPUB");
    os_remove("/Trip/b.txt");
    os_remove("/Trip/c.mp3");
    os_remove("/Trip");
    stage_language("en");
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_GET_APP, OS_FONT_14, 216, 0},
        {TEXT_UPDATE_APP, OS_FONT_14, 216, 0},
        {TEXT_RENAME, OS_FONT_19_BOLD, 216, 0},
        {TEXT_NEW_FOLDER, OS_FONT_19_BOLD, 216, 0},
        {TEXT_REPLACE, OS_FONT_19_BOLD, 216, 0},
        {TEXT_DELETE, OS_FONT_19_BOLD, 216, 0},
        {TEXT_DELETING, OS_FONT_19_BOLD, 216, 0},
        {TEXT_MOVING, OS_FONT_12_BOLD, 100, 0},
        {TEXT_READING, OS_FONT_12_BOLD, 100, 0},
        {TEXT_RENAME, OS_FONT_15, 216, 0},
        {TEXT_MOVE, OS_FONT_15, 216, 0},
        {TEXT_DELETE, OS_FONT_15, 216, 0},
        {TEXT_NEW_FOLDER, OS_FONT_15, 216, 0},
        {TEXT_PUT_HERE, OS_FONT_15, 216, 0},
        {TEXT_STOP_MOVING, OS_FONT_15, 216, 0},
        {TEXT_REPLACE, OS_FONT_15, 216, 0},
        {TEXT_FILE_EXISTS, OS_FONT_14, 216, 0},
        {TEXT_CARD_OUT, OS_FONT_12_BOLD, 216, 0},
        {TEXT_CANNOT_CONTINUE, OS_FONT_12_BOLD, 216, 0},
        {TEXT_CARD_FULL, OS_FONT_12_BOLD, 216, 0},
        {TEXT_FAILED, OS_FONT_12_BOLD, 216, 0},
        {TEXT_PATH_OPEN, OS_FONT_12_BOLD, 216, 0},
        {TEXT_PATH_LONG, OS_FONT_12_BOLD, 216, 0},
        {TEXT_RECURSIVE, OS_FONT_12_BOLD, 216, 0},
        {TEXT_EXISTS, OS_FONT_12_BOLD, 216, 0},
        {TEXT_NAME, OS_FONT_12_BOLD, 216, 0},
        {TEXT_INVALID, OS_FONT_12_BOLD, 216, 0},
        {TEXT_ENDS, OS_FONT_12_BOLD, 216, 0},
        {TEXT_NAME_LONG, OS_FONT_12_BOLD, 216, 0},
        {TEXT_TAKEN, OS_FONT_12_BOLD, 216, 0},
        {TEXT_STOP, OS_FONT_12_BOLD, 216, 0},
        {TEXT_FOLDER_EMPTY, OS_FONT_17_BOLD, 126, 2},
        {TEXT_CARD_EMPTY, OS_FONT_17_BOLD, 126, 2},
        {TEXT_NO_CARD, OS_FONT_17_BOLD, 126, 2},
        {TEXT_UNREADABLE, OS_FONT_17_BOLD, 126, 2},
        {TEXT_CARD_BAD, OS_FONT_17_BOLD, 126, 2},
        {TEXT_MENU, OS_FONT_14, 126, 2},
        {TEXT_PUT_CARD, OS_FONT_14, 126, 2},
        {TEXT_BACK, OS_FONT_14, 126, 2},
        {TEXT_AGAIN, OS_FONT_14, 126, 2},
        /* The card: what is on it, each with a number like 12.3, and what is free. */
        {TEXT_MUSIC, OS_FONT_12_BOLD, 66, 0},
        {TEXT_PHOTOS, OS_FONT_12_BOLD, 66, 0},
        {TEXT_RECORDINGS, OS_FONT_12_BOLD, 73, 0}, /* 12.3 ends 7 px before the next one. */
        {TEXT_REST, OS_FONT_12_BOLD, 66, 0},
        {TEXT_GB_FREE, OS_FONT_17_BOLD, 120, 0},
        {TEXT_MB_FREE, OS_FONT_17_BOLD, 120, 0},
        {TEXT_KB_FREE, OS_FONT_17_BOLD, 120, 0},
        /* The editor, and its question with two buttons and the way back. */
        {TEXT_SAVED, OS_FONT_12_BOLD, 100, 0},
        {TEXT_TOO_LONG, OS_FONT_12_BOLD, 120, 0},
        {TEXT_NOT_SAVED, OS_FONT_12_BOLD, 100, 0},
        {TEXT_SEARCH, OS_FONT_15_BOLD, 216, 0},
        {TEXT_NONE, OS_FONT_14, 100, 0},
        {TEXT_SAVE_CHANGES, OS_FONT_17_BOLD, 216, 0},
        {TEXT_SAVE, OS_FONT_14_BOLD, 72, 0},
        {TEXT_DISCARD, OS_FONT_14_BOLD, 72, 0},
        {TEXT_ESC_WRITE, OS_FONT_12, 60, 0},
        {TEXT_CARD_OUT, OS_FONT_17_BOLD, 216, 0},
        {TEXT_CARD_FULL, OS_FONT_17_BOLD, 216, 0},
        {TEXT_FAILED, OS_FONT_17_BOLD, 216, 0},
        {TEXT_OLD_KEPT, OS_FONT_14, 216, 0},
    };
    WORDS_FIT(places);
    both_fit(TEXT_KEEP, OS_FONT_14_BOLD, TEXT_REPLACE, OS_FONT_14_BOLD, 184);
    both_fit(TEXT_KEEP, OS_FONT_14_BOLD, TEXT_DELETE, OS_FONT_14_BOLD, 184);
    /* The longest date, and what a file is. */
    for (int l = 0; l < TEXT_LANGUAGES; l++) {
        const char *lang = text_codes[l];
        char line[64];
        for (int m = 0; m < 12; m++) {
            text_changed(lang, line, sizeof line, 28, text_in(lang, months[m]), 2026, "20:48");
            CHECK(fits(lang, line, OS_FONT_14, 216, 0));
        }
        text_info(lang, line, sizeof line, text_in(lang, TEXT_PICTURE), "1008,8 KB");
        CHECK(fits(lang, line, OS_FONT_14, 216, 0));
    }
}

int main(void)
{
    open_in_app();
    words();
    nothing_there("pl");
    for (int i = 0; i < LANGUAGES; i++)
        nothing_there(languages[i]);
    deletion_labels();
    browsing();
    reading();
    changing();
    stopping();
    card();
    crowds();
    no_card();
    cyrillic();
    editor_pictures();
    editor_bytes();
    editor_failures();
    editor_leaving();
    editor_random();
    editor_large();
    show_pictures();
    strip_stays_behind();
    card_was_out();
    card_out_of_a_photo();
    replacing();
    stage_forget();
    TEST_END();
}
