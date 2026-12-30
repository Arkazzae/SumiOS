/* os_opener, os_open_with and os_opened, and what the desktop does after them,
 * over the real card code. The desktop, the app host and the library are
 * stand-ins here: open_preview.h has the real ones. */
#include "sumios/files.h"
#include "sumios/system.h"
#include "system/opener.h"

static const opener_known_t openers_known[] = {
    {"epub", "reader", "Reader", "pl\0Czytnik\0"},
    {"gb", "gameboy", "Game Boy", NULL},
    {"txt", "editor", "Editor", NULL},
    {"txt", "reader", "Reader", "pl\0Czytnik\0"},
    {NULL, NULL, NULL, NULL},
};
#define S3_OPENERS_READY
#include "../openwith.c"
#include "../card/files.h"
#include "../card/volume.h"
#include "files_disk.h"
#include "test.h"

/* ---- The rest of the system ---- */

static const char *running; /* The open app, or NULL. */
static bool in_key, lost, can_start = true;
static int closes, launches;
static char started[16], store_page[16], refused[16];
static s3_preferences_t preferences = {.language = "pl"};
static const char *const listed[] = {"files", "reader", "words"};

const s3_preferences_t *s3_preferences(void) { return &preferences; }
bool s3_app_keyed(void) { return running && in_key; }
const char *s3_app_id(void) { return running ? running : ""; }
void s3_app_close(void)
{
    ++closes;
    running = NULL;
}
bool s3_app_lost(void) { return lost; }
bool os_time(os_time_t *out) { (void)out; return false; }
int s3_apps_find(const char *id)
{
    CHECK(!running); /* The library has its memory only then. */
    for (int k = 0; k < 3; ++k)
        if (!strcmp(listed[k], id))
            return k;
    return -1;
}
void s3_select(desktop_t *d, unsigned selection) { d->selection = selection; }
void s3_reselect(desktop_t *d) { (void)d; }
bool s3_launch(desktop_t *d)
{
    CHECK(!running && d->view != HOME); /* So that the key held goes nowhere. */
    ++launches;
    running = can_start ? listed[d->selection - APPS] : NULL;
    strcpy(started, listed[d->selection - APPS]);
    d->view = can_start ? APPS : HOME;
    return can_start;
}
bool s3_launched(desktop_t *d, int answer)
{
    CHECK_EQ(answer, S3_APPS_GONE);
    strcpy(refused, d->app);
    d->view = HOME;
    return false;
}
void s3_home_open_store(desktop_t *d, const char *id)
{
    CHECK(!running && d->view == HOME);
    strcpy(store_page, id);
}
void s3_apps_openers(opener_list_t *list)
{
    opener_add(list, "words", "Words are more than thirty-one byt\xc5\xbc", NULL, "txt\0zz\0", false);
    opener_add(list, "cut", "123456789012345678901234567890\xc5\xbc", NULL, "zz\0", false);
    opener_add(list, "reader", "Reader", "pl\0Czytnik\0", "epub\0", true);
    opener_add(list, "vanished", "Vanished", NULL, "epub\0", false);
    opener_missing(list);
}

/* ---- Help ---- */

static desktop_t d;

static void put(const char *path)
{
    os_file_t *f = os_open(path, OS_WRITE);
    CHECK(f && os_write(f, "x", 1) && os_close(f));
}

/* `from` is open, with nothing left from before. */
static void app(const char *from)
{
    s3_open_forget();
    running = from;
    d = (desktop_t){.view = APPS, .selection = APPS, .shell = true, .motion = MOTION_READING};
    in_key = true;
    can_start = true;
    closes = launches = 0;
    started[0] = store_page[0] = refused[0] = 0;
}

static const char *path_of(void)
{
    static char path[OS_PATH_MAX + 1];
    return os_opened(path, sizeof path) ? path : "";
}

/* ---- The tests ---- */

static void lists(void)
{
    os_opener_t o;
    app("files");
    CHECK(os_opener("TXT", 0, &o) && !strcmp(o.id, "words") && o.state == OS_OPENER_READY);
    CHECK_EQ(strlen(o.name), 31);
    CHECK(os_opener("txt", 1, &o) && !strcmp(o.id, "reader") && o.state == OS_OPENER_OLD);
    CHECK(!strcmp(o.name, "Czytnik"));
    CHECK(os_opener("txt", 2, &o) && !strcmp(o.id, "editor") && o.state == OS_OPENER_MISSING);
    CHECK(!os_opener("txt", 3, &o) && !os_opener("txt", -1, &o));
    CHECK(!os_opener("zip", 0, &o) && !os_opener("", 0, &o) && !os_opener(".txt", 0, &o));
    CHECK(!os_opener(NULL, 0, &o) && !os_opener("txt", 0, NULL));
    CHECK(os_opener("zz", 0, &o) && !strcmp(o.name, "123456789012345678901234567890")); /* Not half a letter. */
    memcpy(preferences.language, "ru", 3);
    CHECK(os_opener("epub", 0, &o) && !strcmp(o.name, "Reader"));
    memcpy(preferences.language, "pl", 3);
}

static void refusals(void)
{
    static char longest[OS_PATH_MAX + 2];
    memset(longest, 'a', sizeof longest - 1);
    longest[0] = '/';
    memcpy(longest + sizeof longest - 6, ".epub", 6);
    const char *const bad[] = {"book.epub", "../book.epub", "/books/../book.epub", "/./book.epub", "//book.epub",
                               "/none.epub", "/folder.epub", "/book.epub/", "/book", "", "/chat.txt", "/link.txt", longest, NULL};
    CHECK(os_make_folder("/folder.epub"));
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        app("files");
        const char *id = bad[i] && strstr(bad[i], ".txt") ? "words" : "reader";
        if (os_open_with(bad[i], id)) {
            printf("%s:%d: %s\n", __FILE__, __LINE__, bad[i]);
            ++test_failures;
        }
        CHECK(!s3_open_asked(&d) && !closes);
    }
    /* The system's own file is there, only not for an app. */
    os_entry_t e;
    volume_private = true;
    CHECK(os_look("/chat.txt", &e));
    volume_private = false;

    app("files");
    CHECK(!os_open_with("/book.epub", "words") && !os_open_with("/book.epub", "nobody")); /* Not its ending. */
    CHECK(!os_open_with("/book.epub", NULL) && !os_open_with("/book.epub", ""));
    in_key = false;
    CHECK(!os_open_with("/book.epub", "reader"));
    in_key = true;
    running = NULL;
    CHECK(!os_open_with("/book.epub", "reader"));
    running = "files";
    CHECK(!s3_open_asked(&d) && !closes);

    /* A refused call does not spoil the one before it, and one is all. */
    CHECK(os_open_with("/book.epub", "reader"));
    CHECK(!os_open_with("/other.epub", "reader") && !os_open_with("/none.epub", "reader"));
    CHECK(s3_open_asked(&d) && !strcmp(path_of(), "/book.epub"));
}

static void there_and_back(void)
{
    app("files");
    CHECK(os_open_with("/book.epub", "reader"));
    CHECK(closes == 0 && !*path_of()); /* The app that asked goes on to the end of its key. */
    lost = true;
    CHECK(s3_open_asked(&d));
    CHECK(closes == 1 && launches == 1 && d.view == APPS && d.lost && d.motion == MOTION_IDLE);
    lost = false;
    char small[8];
    CHECK(!os_opened(small, sizeof small) && !os_opened(NULL, 100));
    running = "words";
    CHECK(!*path_of());
    running = "reader";
    CHECK(!strcmp(path_of(), "/book.epub") && !*path_of());
    CHECK(!s3_open_asked(&d)); /* The next keys do nothing more. */
    CHECK(s3_open_back(&d) && !strcmp(started, "files") && closes == 2 && d.view == APPS);
    CHECK(!*path_of() && !s3_open_back(&d) && closes == 2);

    /* Capitals in the name. */
    app("files");
    CHECK(os_open_with("/BOOK2.EPUB", "reader") && s3_open_asked(&d) && !strcmp(path_of(), "/BOOK2.EPUB"));

    /* No way back after the lock or G0. */
    s3_open_locked();
    CHECK(!s3_open_back(&d) && closes == 1);
    app("files");
    CHECK(os_open_with("/book.epub", "reader") && s3_open_asked(&d));
    s3_open_forget();
    CHECK(!*path_of() && !s3_open_back(&d));
    app("files");
    CHECK(os_open_with("/book.epub", "reader") && s3_open_asked(&d));
    s3_open_locked();
    CHECK(!strcmp(path_of(), "/book.epub") && !s3_open_back(&d));

    /* An app the list had, which the library cannot find: home names it. */
    app("files");
    CHECK(os_open_with("/book.epub", "vanished") && s3_open_asked(&d));
    CHECK(!strcmp(refused, "vanished") && !launches && d.view == HOME);
}

/* Home leaves an empty note alone, the start clears all of it. */
static void clearing(void)
{
    static const opener_note_t empty;
    app("files");
    CHECK(os_open_with("/book.epub", "reader"));
    s3_open_forget();
    CHECK(!memcmp(S3_OPEN_NOTE, &empty, sizeof empty));
    S3_OPEN_NOTE->path[9] = 'x';
    s3_open_forget();
    CHECK_EQ(S3_OPEN_NOTE->path[9], 'x');
    s3_open_start();
    CHECK(!memcmp(S3_OPEN_NOTE, &empty, sizeof empty));
    memset(S3_OPEN_NOTE, 0xa5, sizeof empty);
    s3_open_start();
    CHECK(!memcmp(S3_OPEN_NOTE, &empty, sizeof empty));
}

static void stores(void)
{
    static const struct {
        const char *path, *id;
    } shops[] = {{"/game.gb", "gameboy"}, {"/note.txt", "reader"}};
    for (int i = 0; i < 2; ++i) {
        app("files");
        CHECK(os_open_with(shops[i].path, shops[i].id) && s3_open_asked(&d));
        CHECK(!strcmp(store_page, shops[i].id) && closes == 1 && !launches && d.view == HOME);
        running = shops[i].id; /* Installed and opened later, it gets no file. */
        CHECK(!*path_of() && !s3_open_back(&d));
    }
    /* The small launcher has no Store. */
    app("files");
    d.shell = false;
    CHECK(os_open_with("/game.gb", "gameboy") && s3_open_asked(&d) && !*store_page && d.view == HOME);
}

int main(void)
{
    files_fixture(true);
    put("/book.epub");
    put("/BOOK2.EPUB");
    put("/other.epub");
    put("/game.gb");
    put("/note.txt");
    lists();
    refusals();
    there_and_back();
    stores();
    clearing();
    s3_files_release();
    TEST_END();
}
