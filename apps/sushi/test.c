#include "test.h"
#include "../common/scene.h"
#include "../qr/qr.h"
#include "ops.h"
#include "stage/stage.h"
#include "text.h"

extern const os_app_t app_sushi;

/* The app once more, on a device as it is: the computer has no name, its queue fills up in the middle of
 * a picture, operations take time, and the power can go at any write. */
static bool slow_send(unsigned id, const uint8_t *bytes, size_t size);
static void nameless(os_hid_t *out);
static int slow_run(const step_t *step, const uint8_t *in, size_t n, uint8_t *out, size_t cap, int *bad);
static os_file_t *weak_open(const char *path, os_mode_t mode);
static bool weak_write(os_file_t *f, const void *data, size_t n);
static bool weak_remove(const char *path);
static bool weak_rename(const char *from, const char *to);
static bool weak_save(const char *name, const void *data, size_t n);
#define app_sushi    app_there
#define os_hid_send  slow_send
#define os_hid_state nameless
#define op_run       slow_run
#define os_open      weak_open
#define os_write     weak_write
#define os_remove    weak_remove
#define os_rename    weak_rename
#define os_save      weak_save
#include "app.c"
#undef app_sushi
#undef os_hid_send
#undef os_hid_state
#undef op_run
#undef os_open
#undef os_write
#undef os_remove
#undef os_rename
#undef os_save

static const char packed[] =
    "H4sIAAAAAAAC/6tWKs/IV7JSys4sSc5IzVPSUSpJTMpJVbIy11HKTc0rVbKKVspNzM4ESuRlpmcWgRglqWCRWB2l/AKgFq"
    "uSotLUWgADkydvSQAAAA==";
static const char meeting[] = "Spotkanie o 18:00", note64[] = "U3BvdGthbmllIG8gMTg6MDA=";

/* --- Hands --- */

static void press(unsigned code)
{
    stage_press(code, 0);
}

static void down(int n)
{
    while (n--)
        press(OS_KEY_DOWN);
}

static void enter(void)
{
    press(OS_KEY_ENTER);
    stage_wait(400);
}

static void esc(void)
{
    press(OS_KEY_ESC);
}

/* Everything on the card goes away. */
static void wipe(void)
{
    static char name[OS_PATH_MAX + 2];
    stage_card_in(true);
    bool more = true;
    for (int turn = 0; more; turn++) {
        CHECK(turn < 5000); /* The card has room for far fewer. */
        if (turn == 5000)
            return;
        more = false;
        bool folder;
        const void *data;
        size_t size;
        const char *path;
        for (int at = 0; (path = stage_card_next(&at, &folder, &data, &size));) {
            if (!path[1])
                continue;
            snprintf(name, sizeof name, "%s", path);
            if (os_remove(name)) {
                more = true;
                break;
            }
        }
    }
}

static void begin(const char *language)
{
    if (stage_is_open())
        stage_close();
    stage_forget();
    wipe();
    stage_card_space(1 << 20);
    stage_values_full(false);
    stage_time(&(os_time_t){.year = 2026, .month = 12, .day = 17, .hour = 14, .minute = 5});
    stage_language(language);
    stage_open(&app_sushi);
}

static void restart(void)
{
    stage_close();
    stage_open(&app_sushi);
}

/* Finds an operation on the belt by its name, and takes it. */
static void use(const char *name)
{
    press(OS_KEY_TAB);
    stage_type(name);
    enter();
}

static bool file_is(const char *path, const char *text)
{
    const char *t = stage_file_text(path);
    if (!t || strcmp(t, text)) {
        printf("%s: \"%s\"\n", path, t ? t : "(none)");
        return false;
    }
    return true;
}

static int files_in(const char *folder)
{
    int n = 0;
    bool is_folder;
    const void *data;
    size_t size, k = strlen(folder);
    const char *path;
    for (int at = 0; (path = stage_card_next(&at, &is_folder, &data, &size));)
        n += !is_folder && !strncmp(path, folder, k) && path[k] == '/' && !strchr(path + k + 1, '/');
    return n;
}

/* The result of the open plate, as the file that it becomes. */
static const char *served(void)
{
    static int turn;
    os_time_t t = {.year = 2027, .month = 1, .day = 1, .hour = 9, .minute = (uint8_t)(turn / 60 % 60),
                   .second = (uint8_t)(turn % 60)};
    static char path[64];
    turn++;
    stage_time(&t);
    press(OS_KEY_RIGHT);
    press(OS_KEY_RIGHT);
    enter();
    down(2);
    enter();
    esc();
    snprintf(path, sizeof path, "/sushi/%s-20270101-09%02d%02d.txt",
             text_in(os_language(), TEXT_FILE_NAME), t.minute, t.second);
    const char *text = stage_file_text(path);
    return text ? text : "(no file)";
}

/* --- The device as it is --- */

/* Room in the computer's queue. */
static int room_left = 1000000;

static bool slow_send(unsigned id, const uint8_t *bytes, size_t size)
{
    if (!room_left)
        return false;
    room_left--;
    return os_hid_send(id, bytes, size);
}

static void nameless(os_hid_t *out)
{
    os_hid_state(out);
    out->peer[0] = 0;
}

/* What the operations have taken, and what one takes for each 1000 bytes, in microseconds. */
static int64_t taken_time, cost;
static int64_t in_picture, longest_picture;

static int slow_run(const step_t *step, const uint8_t *in, size_t n, uint8_t *out, size_t cap, int *bad)
{
    int64_t took = cost * (int64_t)n / 1000;
    taken_time += took;
    in_picture += took;
    return op_run(step, in, n, out, cap, bad);
}

/* The clock of the stage does not see what an operation takes, so its time is added here. */
static int64_t slow_draw(void *app, gfx_surface_t *s, int64_t now)
{
    in_picture = 0;
    int64_t late = taken_time, next = app_there.draw(app, s, now + late);
    longest_picture = in_picture > longest_picture ? in_picture : longest_picture;
    return next == OS_NEVER ? next : next - late;
}

static bool slow_key(void *app, const os_key_t *key, int64_t now)
{
    return app_there.key(app, key, now + taken_time);
}

static const app_t *inside; /* What the app remembers. */

static void seen_open(void *app, int64_t now)
{
    inside = app;
    app_there.open(app, now);
}

static os_app_t device; /* Set in main. */

/* Writes until the power goes, -1 for always. The one that is cut leaves half of its data. */
static int power = -1;

static bool powered(void)
{
    if (power > 0)
        power--;
    return power != 0;
}

static os_file_t *weak_open(const char *path, os_mode_t mode)
{
    return mode == OS_READ || powered() ? os_open(path, mode) : NULL;
}

static bool weak_write(os_file_t *f, const void *data, size_t n)
{
    bool before = power != 0, on = powered();
    if (!on && before)
        os_write(f, data, n / 2);
    return on && os_write(f, data, n);
}

static bool weak_remove(const char *path)
{
    return powered() && os_remove(path);
}

static bool weak_rename(const char *from, const char *to)
{
    return powered() && os_rename(from, to);
}

static bool weak_save(const char *name, const void *data, size_t n)
{
    return powered() && os_save(name, data, n);
}

/* --- Every screen --- */

enum { EN = 1, PL = 2, RU = 4, ES = 8, FR = 16, DE = 32, ALL = EN | PL | RU | ES | FR | DE };
static int tongue;

/* A picture in the languages of the mask. English ones have the short name. */
static void shot(const char *name, int in)
{
    static const char *const ending[] = {[EN] = "", [PL] = "-pl", [RU] = "-ru", [ES] = "-es", [FR] = "-fr", [DE] = "-de"};
    char whole[60];
    if (!(in & tongue))
        return;
    snprintf(whole, sizeof whole, "%s%s", name, ending[tongue]);
    if (!stage_picture(whole)) {
        printf("%s\n", whole);
        test_failures++;
    }
}

static void test_screens(const char *language, int which)
{
    static uint8_t large[400000];
    const char *word = which == RU ? "Привет" : "sushi o 18:00";
    tongue = which;
    begin(language);
    for (size_t i = 0; i < sizeof large; i++)
        large[i] = (uint8_t)(i * 7 % 251);
    shot("start", ALL);
    down(1);
    shot("start-row", PL);
    down(4);
    shot("start-end", ALL);

    begin(language);
    down(1);
    enter();
    down(1);
    stage_wait(300);
    shot("password-row", ES | FR | DE);

    /* From Base64 through gzip to JSON. */
    begin(language);
    stage_type(note64);
    shot("type", EN | PL | RU);
    press(OS_KEY_ENTER);
    stage_wait(60);
    shot("flies", PL);
    stage_wait(400);
    shot("value", EN | PL);
    esc();
    stage_type(packed);
    enter();
    shot("bytes", PL);
    enter();
    enter();
    shot("json", EN | PL);
    press(OS_KEY_UP);
    press(OS_KEY_LEFT);
    press(OS_KEY_LEFT);
    shot("steps", EN | PL | ES | FR | DE);
    press(OS_KEY_RIGHT);
    press(' ');
    press(OS_KEY_RIGHT);
    shot("step-off", ALL);
    press(OS_KEY_LEFT);
    press(' ');
    enter();
    enter();
    shot("serve", EN | PL | RU);
    enter();
    shot("code", EN | PL | RU);
    enter();
    shot("code-saved", PL);
    esc();
    down(2);
    enter();
    shot("saved", EN | PL);
    down(1);
    enter();
    shot("name-empty", EN | PL);
    stage_type("Maki 7");
    shot("name", PL);
    enter();
    shot("recipe-saved", PL);
    enter();
    stage_type("Maki 7");
    enter();
    shot("replace", EN | PL | RU);
    esc();
    esc();
    esc();
    esc();

    /* A token says so when nobody has checked its signature. */
    stage_type("eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiJraXRjaGVuIn0.c2FtcGxl");
    use("jwt");
    if (which == PL)
        shot("token", PL);
    enter();
    shot("token-tidy", EN | PL | RU);
    esc();

    /* The belt. */
    stage_type(word);
    enter();
    shot("belt", EN | PL | RU);
    down(2);
    stage_wait(60);
    shot("belt-moves", PL);
    stage_wait(300);
    press(OS_KEY_RIGHT);
    down(2);
    stage_wait(300);
    stage_type("sha");
    stage_wait(100);
    shot("search", PL);
    stage_type("zzz");
    shot("nothing-found", ALL);
    esc();
    esc();
    stage_type("Gur frperg vaterqvrag vf jnfnov");
    shot("caesar", PL);
    use("caesar");
    shot("shifts", EN | PL | RU);
    esc();
    esc();
    stage_type("3e150405040a4b5e41410402030e");
    use("from-hex");
    use("xor");
    shot("key-empty", PL);
    stage_type("maki");
    shot("key", EN | PL);
    esc();
    esc();
    stage_type("Ala ma kota!");
    press(OS_KEY_TAB);
    stage_type("base64");
    press(OS_KEY_DOWN);
    stage_wait(400);
    shot("does-not-fit", ALL);
    enter();
    shot("broken", EN | PL | RU);
    esc();
    esc();
    stage_type("Ala ma kota, a kot ma Ale");
    use("count");
    shot("count", EN | PL | RU);
    esc();
    stage_type("192.168.1.77/26");
    use("subnet");
    shot("subnet", EN | PL | RU);
    CHECK(!strncmp(served(), "network 192.168.1.64\nbroadcast ", 31)); /* Plain in a file. */
    esc();
    stage_type("4539148803436466");
    use("luhn");
    shot("card-number", EN | PL | RU);
    esc();
    stage_type("Sushi z ogorkiem");
    use("to-vigenere");
    stage_type("12");
    shot("key-refused", EN | PL | RU);
    enter(); /* It does not go to the board. */
    press(OS_KEY_BACKSPACE);
    press(OS_KEY_BACKSPACE);
    stage_type("ryz");
    shot("key-vigenere", PL);
    esc();
    esc();

    /* The card. */
    stage_file("/notes/a.txt", "a");
    stage_file("/notes/token.jwt", "eyJhbGciOiJIUzI1NiJ9");
    stage_bytes("/notes/firmware.bin", large, sizeof large);
    stage_file("/empty/x", "");
    CHECK(os_remove("/empty/x"));
    down(3);
    enter();
    shot("files", EN | PL | RU);
    enter();
    shot("empty-folder", ALL);
    press(OS_KEY_BACKSPACE);
    stage_wait(200);
    down(1);
    enter();
    shot("folder", PL);
    down(1);
    enter();
    shot("large", EN | PL | RU);
    down(4);
    stage_wait(300);
    press(OS_KEY_ENTER);
    stage_wait(600);
    shot("cutting", EN | PL);
    stage_wait(9000);
    shot("sum", PL);
    esc();
    down(3);
    enter();
    press(OS_KEY_UP);
    stage_file("/notes/a.txt", "");
    enter();
    shot("empty-file", EN | PL | RU);
    esc();
    stage_wait(200);
    /* A large file that somebody changes. */
    down(1);
    enter();
    down(1);
    press(OS_KEY_ENTER);
    stage_wait(100);
    large[0]++;
    stage_bytes("/notes/firmware.bin", large, sizeof large - 5);
    stage_wait(5000);
    shot("file-changed", EN | PL | RU);
    esc();
    stage_wait(200);
    esc();
    esc();
    CHECK(stage_is_open());

    /* The history. */
    stage_file("/sushi/history/000200.txt", "no sushi here");
    down(2);
    enter();
    shot("history", EN | PL | RU);
    down(1);
    press(OS_KEY_BACKSPACE);
    shot("remove", EN | PL | RU);
    esc();
    CHECK(stage_is_open());
    press(OS_KEY_UP);
    press(OS_KEY_UP);
    enter();
    shot("remove-all", EN | PL | RU);
    press(OS_KEY_RIGHT);
    enter();
    shot("history-empty", ALL);
    esc();

    /* The recipes. */
    CHECK(os_remove("/sushi/recipes.txt"));
    down(4);
    enter();
    shot("recipes", EN | PL | RU);
    enter();
    shot("start-recipe", EN | PL | RU);
    stage_type("H4sIAAAAAAAC");
    shot("type-recipe", PL);
    esc();
    stage_file("/sushi/recipes.txt", "");
    down(4);
    enter();
    shot("no-recipes", ALL);
    esc();

    /* A computer's text. */
    down(5);
    enter();
    shot("inbox", ALL);
    stage_file("/sushi/inbox.txt", note64);
    stage_wait(1100);
    shot("arrived", PL);
    esc();

    /* Without a card. */
    stage_card_in(false);
    stage_forget();
    down(2);
    enter();
    shot("history-no-card", EN | PL | RU);
    esc();
    down(3);
    enter();
    shot("no-card", ALL);
    esc();
    down(5);
    enter();
    stage_wait(600);
    shot("inbox-no-card", EN | PL | RU);
    stage_card_in(true);
    stage_close();
}

/* --- Widths --- */

static int widest(const char *t, os_font_t font, int room, const char *where)
{
    int w = width(t, font);
    if (w > room)
        printf("%s: \"%s\" is %d wide, there is room for %d\n", where, t, w, room);
    return w <= room;
}

/* Every text that has a place of its own fits it, in every language, with the longest values. */
static void test_widths(void)
{
    static const struct {
        int text;
        os_font_t font;
        int room;
    } places[] = {
        {TEXT_WHAT_IS_IT, Title, 170},
        {TEXT_WHAT_IS_IT, Medium, 138},
        {TEXT_MAKE, RowB, 150},
        {TEXT_HISTORY_ROW, RowB, 150},
        {TEXT_FILE_ROW, RowB, 150},
        {TEXT_RECIPES_ROW, RowB, 150},
        {TEXT_COMPUTER, RowB, 150},
        {TEXT_FILE_ROW, Title, 208},
        {TEXT_COMPUTER, Medium, 146},
        {TEXT_NOTHING, Small, 212},
        {TEXT_CHOOSE_NEXT, Small, 180},
        {TEXT_WHICH_READS, SmallB, 216},
        {TEXT_ROT13, SmallB, 176},
        {TEXT_NO_FIT, Caption, 108},
        {TEXT_TOO_LONG_HERE, Caption, 176},
        {TEXT_WANTS_KEY, Caption, 176},
        {TEXT_NO_OPERATION, Small, 176},
        {TEXT_KEY_FIELD, Medium, 172},
        {TEXT_KEY_LETTERS, Small, 216},
        {TEXT_RESULT_TOO_LONG, Row, 162},
        {TEXT_RESULT_LIMIT, Small, 162},
        {TEXT_HEAD, SmallB, 176},
        {TEXT_HEAD_HINT, Caption, 176},
        {TEXT_SUM_HINT, Caption, 176},
        {TEXT_LUHN_VALID, Mono, 216},
        {TEXT_SIGNATURE, Caption, 140},
        {TEXT_NOT_BINARY, Row, 162},
        {TEXT_NOT_MORSE, Row, 162},
        {TEXT_NOT_IN_MORSE, Row, 162},
        {TEXT_CUT_PERCENT, Row, 162},
        {TEXT_CUT_ESCAPE, Row, 162},
        {TEXT_NOT_SECONDS, Row, 162},
        {TEXT_NOT_DATE, Row, 162},
        {TEXT_NOT_NUMBER, Row, 162},
        {TEXT_NO_NUMBERS, Row, 162},
        {TEXT_NOT_SUBNET, Row, 162},
        {TEXT_NOT_CHMOD, Row, 162},
        {TEXT_NOT_DIGITS, Row, 162},
        {TEXT_NO_LINKS, Row, 162},
        {TEXT_NEWER_SYSTEM, Caption, 176},
        {TEXT_NEWER_SYSTEM, CaptionB, 168},
        {TEXT_NEWER_HINT, Caption, 168},
        {TEXT_NO_TIME, Caption, 176},
        {TEXT_ENTER_SAVES, Caption, 90},
        {TEXT_SAYS_NOT_SAVED, CaptionB, 90},
        {TEXT_SAYS_FULL, CaptionB, 90},
        {TEXT_SAYS_NO_CARD, CaptionB, 90},
        {TEXT_NAME_FIELD, Medium, 200},
        {TEXT_NAME_HINT, Small, 216},
        {TEXT_NO_COMPUTER, SmallB, 168},
        {TEXT_COMPUTER_THERE, SmallB, 168},
        {TEXT_PAIR, Caption, 168},
        {TEXT_PLUG_USB, Caption, 168},
        {TEXT_NO_BLUETOOTH, SmallB, 168},
        {TEXT_NO_BLUETOOTH_HINT, Caption, 168},
        {TEXT_NO_USB, SmallB, 168},
        {TEXT_NO_USB_HINT, Caption, 168},
        {TEXT_ENTER_TYPES, Caption, 168},
        {TEXT_TYPING_NOW, CaptionB, 126},
        {TEXT_TYPED, SmallB, 168},
        {TEXT_TYPING_STOPPED, SmallB, 168},
        {TEXT_CONNECTION_LOST, SmallB, 168},
        {TEXT_DAMAGED, RowB, 208},
        {TEXT_REMOVE_ALL, Small, 208},
        {TEXT_EXAMPLE_DUMP, RowB, 123},
        {TEXT_EXAMPLE_TOKEN, RowB, 150},
        {TEXT_EXAMPLE_SUM, RowB, 150},
        {TEXT_INBOX_COMMAND, Caption, 216},
    };
    /* Two texts on a line, with a gap. */
    static const struct {
        int left;
        os_font_t font;
        int right;
        int room;
    } pairs[] = {
        {TEXT_BY_CODE, RowB, TEXT_BY_CODE_SUB, 203},
        {TEXT_BY_CODE, RowB, TEXT_SAYS_TOO_LONG, 203},
        {TEXT_BY_CODE, RowB, TEXT_SAYS_NO_TEXT, 203},
        {TEXT_BY_COMPUTER, RowB, TEXT_BY_COMPUTER_SUB, 203},
        {TEXT_BY_COMPUTER, RowB, TEXT_FACT_BYTES, 203},
        {TEXT_BY_COMPUTER, RowB, TEXT_SAYS_EMPTY, 203},
        {TEXT_BY_CARD, RowB, TEXT_SAYS_EMPTY, 203},
        {TEXT_BY_CARD, RowB, TEXT_SAYS_FULL, 203},
        {TEXT_BY_CARD, RowB, TEXT_SAYS_NOT_SAVED, 203},
        {TEXT_BY_RECIPE, RowB, TEXT_SAYS_NO_STEPS, 203},
        {TEXT_BY_RECIPE, RowB, TEXT_SAYS_FULL_FILE, 203},
        {TEXT_BY_RECIPE, RowB, TEXT_SAYS_NOT_SAVED, 203},
        {TEXT_MAKE, SmallB, TEXT_SPACE_NEW, 212},
        {TEXT_HISTORY_ROW, Title, TEXT_READING, 206},
        {TEXT_RECIPES_ROW, Title, TEXT_NOT_ALL, 206},
        {TEXT_RECIPES_ROW, Title, TEXT_SAYS_FULL_FILE, 206},
        {TEXT_FILE_ROW, Title, TEXT_READING, 206},
    };
    static const int facts[] = {
        TEXT_FACT_CHARACTERS, TEXT_FACT_WORDS, TEXT_FACT_LINES,   TEXT_FACT_BYTES,
        TEXT_FACT_ENTROPY,    TEXT_FACT_COUNT, TEXT_FACT_SUM,     TEXT_FACT_MEAN,
        TEXT_FACT_MIN,        TEXT_FACT_MAX,   TEXT_FACT_NETWORK, TEXT_FACT_BROADCAST,
        TEXT_FACT_FIRST,      TEXT_FACT_LAST,  TEXT_FACT_MASK,    TEXT_FACT_HOSTS,
    };
    static const int questions[][2] = {{TEXT_REMOVE_ASK, TEXT_REMOVE},
                                       {TEXT_REMOVE_ALL_ASK, TEXT_REMOVE},
                                       {TEXT_REPLACE_ASK, TEXT_REPLACE}};
    static const char *const kinds[] = {"Base64", "Base32", "hex", "gzip", "JSON", "JWT"};
    char t[96], sign[32];
    for (int l = 0; l < TEXT_LANGUAGES; l++) {
        const char *in = text_codes[l];
#define THE(id) text_in(in, (text_t)(id))
        for (size_t i = 0; i < sizeof places / sizeof *places; i++)
            CHECK(widest(THE(places[i].text), places[i].font, places[i].room, in));
        for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++) {
            int w = width(THE(pairs[i].right), Caption);
            CHECK(widest(THE(pairs[i].left), pairs[i].font, pairs[i].room - w, in));
        }
        snprintf(t, sizeof t, "…-140508.png");
        CHECK(widest(THE(TEXT_BY_CODE), RowB, 203 - width(t, Caption), in));
        snprintf(t, sizeof t, "140508.txt");
        CHECK(widest(THE(TEXT_SAVED_THERE), RowB, 203 - width(t, Caption), in));
        CHECK(widest(THE(TEXT_TYPED_THERE), RowB, 208, in));
        CHECK(widest(THE(TEXT_RECIPE_KEPT), RowB, 143, in));
        for (size_t i = 0; i < 3; i++) {
            int w = width(THE(TEXT_KEEP), CaptionB) + width(THE(questions[i][1]), CaptionB);
            CHECK(widest(THE(questions[i][0]), RowB, 206 - w - 28, in));
        }
        for (int i = TEXT_FROM_BASE64; i <= TEXT_LUHN; i++) /* On the belt and the tray. */
            CHECK(widest(THE(i), SmallB, 143, in));
        for (int i = TEXT_KIND_CODE; i <= TEXT_KIND_NUMBERS; i++)
            CHECK(widest(THE(i), Caption, 206 - width(THE(TEXT_WHAT_NEXT), Small), in));
        for (size_t i = 0; i < sizeof facts / sizeof *facts; i++) {
            snprintf(t, sizeof t, "%s 255.255.255.255", THE(facts[i]));
            CHECK(widest(t, Mono, 216, in));
        }
        for (size_t i = 0; i < sizeof kinds / sizeof *kinds; i++) {
            text_not_a(in, t, sizeof t, kinds[i]);
            CHECK(widest(t, Row, 162, in));
        }
        text_luhn_invalid(in, t, sizeof t, 8);
        CHECK(widest(t, Mono, 216, in));
        text_at_place(in, t, sizeof t, THE(TEXT_A_SPACE), 8192);
        CHECK(widest(t, Small, 162, in));
        text_caesar_by(in, t, sizeof t, 25);
        CHECK(widest(t, SmallB, 108, in));
        text_step_of(in, t, sizeof t, 7, 7);
        CHECK(widest(t, Caption, 60, in));
        text_quoted(in, sign, sizeof sign, "Щ");
        text_cannot_type(in, t, sizeof t, sign);
        CHECK(widest(t, SmallB, 168, in));
        text_cannot_type(in, t, sizeof t, THE(TEXT_A_SPACE));
        CHECK(widest(t, SmallB, 168, in));
        text_sign_place(in, t, sizeof t, 8192);
        CHECK(widest(t, Caption, 168, in));
        text_typed_of(in, t, sizeof t, 8191, 8192);
        CHECK(widest(t, Caption, 168, in));
        text_signs(in, t, sizeof t, 8192);
        CHECK(widest(t, Caption, 168, in));
        text_more_files(in, t, sizeof t, 4000);
        CHECK(widest(t, Small, 208, in));
        for (int make = 0; make < MAKES; make++)
            for (int i = 0; make_info[make].sizes[i]; i++) { /* The arrows stand at 210. */
                int n = make_info[make].sizes[i];
                switch (make) {
                case PASSWORD: text_password_of(in, t, sizeof t, n); break;
                case PIN: text_pin_of(in, t, sizeof t, n); break;
                case KEY_HEX: text_hex_of(in, t, sizeof t, n); break;
                case KEY_BASE64: text_base64_of(in, t, sizeof t, n); break;
                case NUMBER: text_number_to(in, t, sizeof t, n); break;
                default: text_lorem_of(in, t, sizeof t, n);
                }
                CHECK(widest(t, SmallB, 150, in));
            }
#undef THE
    }
}

/* --- Data and steps --- */

static void test_unpack(void)
{
    begin("en");
    stage_type(packed);
    enter(); /* From Base64, */
    enter(); /* gzip */
    enter(); /* and JSON, all guessed. */
    CHECK(strstr(served(), "\"who\": \"kitchen\""));
    /* The history has the data as it came, with the steps in front. */
    char want[400];
    snprintf(want, sizeof want, "sushi 1 from-base64 gunzip json\n%s", packed);
    CHECK(file_is("/sushi/history/000001.txt", want));
    /* A step less, and it is still the same session. */
    press(OS_KEY_BACKSPACE);
    esc();
    snprintf(want, sizeof want, "sushi 1 from-base64 gunzip\n%s", packed);
    CHECK(file_is("/sushi/history/000001.txt", want));
    CHECK_EQ(files_in("/sushi/history"), 1);
    /* Nothing more is written when it is opened and left. */
    down(2);
    enter();
    enter();
    CHECK(strstr(served(), "{\"who\":\"kitchen\""));
    esc();
    CHECK_EQ(files_in("/sushi/history"), 1);
    /* A text without a step is not kept. */
    stage_type("abc");
    esc();
    CHECK_EQ(files_in("/sushi/history"), 1);
    /* Closing keeps it. */
    stage_type(note64);
    enter();
    restart();
    CHECK(file_is("/sushi/history/000002.txt", "sushi 1 from-base64\nU3BvdGthbmllIG8gMTg6MDA="));
    down(2);
    enter();
    enter();
    CHECK(!strcmp(served(), meeting));
    stage_close();
}

/* The steps can be left out and taken out, and there are at most seven. */
static void test_steps(void)
{
    char big[4000];
    begin("en");
    stage_type("abc");
    use("to-hex");
    press(OS_KEY_UP);
    press(' ');
    press(OS_KEY_DOWN);
    CHECK(!strcmp(served(), "abc"));
    press(OS_KEY_UP);
    press(' ');
    press(OS_KEY_ENTER);
    CHECK(!strcmp(served(), "616263"));
    CHECK(file_is("/sushi/history/000001.txt", "sushi 1 to-hex\nabc"));
    for (int i = 0; i < 7; i++) {
        use("rev");
        stage_wait(300);
    }
    esc();
    CHECK(file_is("/sushi/history/000001.txt",
                  "sushi 1 to-hex reverse reverse reverse reverse reverse reverse\nabc"));
    down(2);
    enter();
    enter();
    tongue = PL;
    press(OS_KEY_LEFT);
    CHECK(stage_picture("seven"));
    press(OS_KEY_UP);
    for (int i = 0; i < 7; i++)
        press(OS_KEY_BACKSPACE);
    CHECK(!strcmp(served(), "abc"));
    esc();
    /* A result that does not fit is something else than data that does not. */
    memset(big, 'a', sizeof big);
    big[sizeof big - 1] = 0;
    stage_file("/big.txt", big);
    down(3);
    enter();
    down(1);
    enter();
    use("to-hex");
    use("to-hex");
    CHECK(stage_picture("too-long"));
    esc();
    esc();
    /* The same inside a recipe that waited. */
    stage_file("/sushi/recipes.txt", "Big\tto-hex to-hex reverse\n");
    down(4);
    enter();
    enter();
    down(3);
    enter();
    enter();
    CHECK(stage_picture("recipe-too-long"));
    stage_close();
}

/* Packed nothing gives nothing, which is no mistake, and cannot be served. */
static void test_nothing(void)
{
    begin("en");
    stage_type("H4sIAAAAAAAC/wMAAAAAAAAAAAA=");
    enter();
    use("gunzip");
    CHECK(stage_picture("nothing"));
    press(OS_KEY_RIGHT);
    press(OS_KEY_RIGHT);
    enter();
    CHECK(stage_picture("nothing-served"));
    for (int i = 0; i < 3; i++) {
        enter();
        down(1);
    }
    CHECK_EQ(files_in("/sushi"), 0);
    esc();
    use("rev"); /* Nothing to turn round. */
    esc();
    esc();
    CHECK(stage_is_open());
    down(2);
    enter();
    enter();
    CHECK(stage_picture("nothing"));
    stage_close();
}

/* With more data than is tried at once the rows do not move. */
static void test_belt(void)
{
    static char big[3000];
    uint16_t first[48];
    begin("en");
    memset(big, 'a', sizeof big - 1);
    stage_file("/big.txt", big);
    down(3);
    enter();
    enter();
    press(OS_KEY_TAB);
    for (int i = 0; i < 40; i++) /* The belt comes in without names, */
        stage_wait(10);
    /* and then they stay where they are while the previews come. */
    memcpy(first, stage_pixels() + 44 * 240 + 56, sizeof first);
    stage_wait(500);
    CHECK(!memcmp(first, stage_pixels() + 44 * 240 + 56, sizeof first));
    CHECK(stage_picture("belt-long"));
    stage_close();

    /* The same with operations that take their time. The rows come at once, in 0.4 s at most, and
     * what fits is above what does not. Afterwards the names stay where they are. */
    static const int costs[] = {0, 100, 600, 2000, 9000};
    static const int least[] = {OPS, OPS, 20, 8, 0};
    for (size_t i = 0; i < sizeof costs / sizeof *costs; i++) {
        taken_time = cost = 0;
        begin("en");
        stage_close();
        stage_file("/big.txt", big);
        stage_open(&device);
        down(3);
        enter();
        enter();
        cost = costs[i];
        longest_picture = 0;
        stage_press(OS_KEY_TAB, 0);
        const app_t *a = inside;
        CHECK(a->coming && !a->rows);
        int64_t from = 0;
        int known = 0;
        for (int k = 0; k < 100 && a->coming; k++) {
            if (!from)
                from = a->now;
            stage_wait(10);
        }
        CHECK(!a->coming && a->rows == OPS);
        CHECK(a->now - from <= 400000);
        /* One operation cannot be divided. */
        int64_t one = cost * (int64_t)(sizeof big - 1) / 1000;
        CHECK(longest_picture <= (one > 12000 ? one : 12000));
        int rank = 0;
        for (int k = a->guessed; k < OPS; k++) {
            int op = a->row[k], state = a->state[op];
            int its = state == FITS || surely_fits(op) ? 0 : state == UNTRIED ? 1 : 2;
            CHECK(its >= rank);
            rank = its;
            known += its != 1;
        }
        CHECK(known >= least[i]);
        uint8_t order[OPS];
        memcpy(order, a->row, OPS);
        for (int k = 0; k < OPS; k++) {
            press(OS_KEY_DOWN);
            stage_wait(100);
        }
        CHECK(!memcmp(order, a->row, OPS));
        /* Enter before the belt is in takes what was searched for. */
        esc();
        stage_press(OS_KEY_TAB, 0);
        CHECK(a->coming);
        stage_press(OS_KEY_ENTER, 0);
        CHECK(a->screen == AT_BELT); /* Nothing has been shown yet. */
        stage_press('r', 0);
        stage_press('e', 0);
        stage_press('v', 0);
        stage_press(OS_KEY_ENTER, 0);
        CHECK(a->screen == AT_VALUE && a->steps == 1 && a->step[0].op == REVERSE);
        stage_close();
    }
    cost = taken_time = 0;
}

/* --- What becomes of it --- */

static uint32_t word_at(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t crc(const uint8_t *p, size_t n)
{
    uint32_t c = ~0u;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++)
            c = c >> 1 ^ (c & 1 ? 0xedb88320 : 0);
    }
    return ~c;
}

/* The picture on the card is a whole PNG with the modules of the code, eight pixels each. */
static void check_png(const char *path, const char *text)
{
    static qr_t q;
    size_t size, at = 8, raw = 0;
    const uint8_t *p = stage_file_bytes(path, &size), *data = NULL;
    static const uint8_t sign[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    CHECK(p != NULL);
    if (!p)
        return;
    CHECK(size > 60 && !memcmp(p, sign, 8));
    int side = (int)word_at(p + 16);
    CHECK_EQ(word_at(p + 20), side);
    CHECK_EQ(p[24], 1); /* Bit. */
    CHECK_EQ(p[25], 0); /* Grey. */
    int seen = 0;
    while (at + 12 <= size) {
        uint32_t n = word_at(p + at);
        CHECK(at + 12 + n <= size);
        if (at + 12 + n > size)
            return;
        CHECK_EQ(word_at(p + at + 8 + n), crc(p + at + 4, n + 4));
        if (!memcmp(p + at + 4, "IDAT", 4)) {
            data = p + at + 8 + 7;
            raw = n - 11;
            CHECK_EQ(p[at + 8] * 256 + p[at + 9], 0x7801);
            CHECK_EQ(p[at + 10], 1);
            CHECK_EQ(p[at + 11] | p[at + 12] << 8, raw);
            CHECK_EQ((p[at + 13] | p[at + 14] << 8) ^ 0xffff, raw);
            uint32_t a = 1, b = 0;
            for (size_t i = 0; i < raw; i++) {
                a = (a + data[i]) % 65521;
                b = (b + a) % 65521;
            }
            CHECK_EQ(word_at(data + raw), b << 16 | a);
        }
        seen++;
        at += 12 + n;
    }
    CHECK_EQ(seen, 3);
    CHECK_EQ(at, size);
    int modules = side / 8 - 8, version = (modules - 17) / 4;
    CHECK_EQ(raw, (size_t)(side / 8 + 1) * (size_t)side);
    if (!data || raw != (size_t)(side / 8 + 1) * (size_t)side)
        return;
    bool same = false; /* With one of the two corrections. */
    for (int level = QR_L; level <= QR_M; level++) {
        if (!qr_encode(&q, text, strlen(text), version, level, -1) || q.size != modules)
            continue;
        bool all = true;
        for (int y = 0; y < side; y++)
            for (int x = 0; x < side; x++) {
                int u = x / 8 - 4, v = y / 8 - 4;
                bool dark = u >= 0 && v >= 0 && u < modules && v < modules && qr_dark(&q, u, v);
                const uint8_t *row = data + y * (side / 8 + 1);
                all = all && !row[0] && (row[1 + x / 8] >> (7 - x % 8) & 1) == !dark;
            }
        same = same || all;
    }
    CHECK(same);
}

static void test_serve(void)
{
    begin("pl");
    stage_type(note64);
    enter();
    enter();
    enter();
    enter(); /* The code, and its picture. */
    check_png("/sushi/wynik-20261217-140502.png", meeting);
    if (files_in("/sushi") != 1)
        CHECK_EQ(files_in("/sushi"), 1);
    enter(); /* Once is enough. */
    CHECK_EQ(files_in("/sushi"), 1);
    esc();
    /* Two files in a second, and none replaces the other. */
    os_time_t t = {.year = 2026, .month = 12, .day = 17, .hour = 8};
    stage_file("/sushi/wynik-20261217-080000.txt", "old");
    stage_time(&t);
    down(2);
    press(OS_KEY_ENTER);
    CHECK(file_is("/sushi/wynik-20261217-080000.txt", "old"));
    CHECK(file_is("/sushi/wynik-20261217-080000-1.txt", meeting));
    /* Without the time there are numbers. */
    stage_time(NULL);
    press(OS_KEY_ENTER);
    press(OS_KEY_ENTER);
    CHECK(file_is("/sushi/wynik-1.txt", meeting));
    CHECK(file_is("/sushi/wynik-2.txt", meeting));
    /* The recipe. */
    down(1);
    enter();
    enter(); /* Without a name nothing happens. */
    CHECK(!stage_file_text("/sushi/recipes.txt"));
    stage_type("Obiad  ");
    enter();
    CHECK(file_is("/sushi/recipes.txt", "Obiad\tfrom-base64\n"));
    esc();
    use("rev");
    enter();
    down(3);
    enter();
    stage_type("Obiad");
    enter();
    esc(); /* Leaves it as it was. */
    CHECK(file_is("/sushi/recipes.txt", "Obiad\tfrom-base64\n"));
    enter();
    press(OS_KEY_RIGHT);
    enter();
    CHECK(file_is("/sushi/recipes.txt", "Obiad\tfrom-base64 reverse\n"));
    esc();
    esc();
    /* Bytes go to the card as they are, and nowhere else. */
    stage_type("00ff10");
    use("from-hex");
    enter();
    CHECK(stage_picture("serve-bytes-pl"));
    enter();
    CHECK(stage_picture("serve-bytes-pl"));
    down(2);
    stage_time(&t);
    press(OS_KEY_ENTER);
    size_t size;
    const void *bytes = stage_file_bytes("/sushi/wynik-20261217-080000.bin", &size);
    CHECK(bytes && size == 3 && !memcmp(bytes, "\x00\xff\x10", 3));
    stage_close();
}

/* The saved rows say what each of them is, and each has the name of its own file. */
static void test_rows(void)
{
    begin("pl");
    stage_close();
    stage_open(&device);
    const app_t *a = inside;
    stage_type(note64);
    enter();
    enter();
    enter();
    enter();
    esc();
    down(2);
    enter();
    CHECK(!strncmp(a->wrote[0], "wynik-", 6) && !strcmp(strrchr(a->wrote[0], '.'), ".png"));
    CHECK(!strncmp(a->wrote[1], "wynik-", 6) && !strcmp(strrchr(a->wrote[1], '.'), ".txt"));
    stage_close();
}

/* A code of 41 modules has them three pixels wide, with two light ones around it. */
static void test_code(void)
{
    char text[110];
    begin("en");
    memset(text, 'k', sizeof text - 1);
    text[sizeof text - 1] = 0;
    int level;
    CHECK_EQ(code_version((const uint8_t *)text, (int)strlen(text), &level), 6);
    stage_type(text);
    press(OS_KEY_ENTER);
    use("lower");
    press(OS_KEY_RIGHT);
    press(OS_KEY_RIGHT);
    enter();
    enter();
    const uint16_t *p = stage_pixels();
    for (int i = 0; i < 21; i++) { /* The square in the corner, */
        CHECK(!p[6 * 240 + 111 + i] && !p[(6 + i) * 240 + 111]);
        CHECK(!p[(134 - 6 - i) * 240 + 111]);
    }
    for (int y = 0; y < 135; y++) /* and nothing dark around. */
        for (int x = 105; x < 240; x++)
            CHECK((x >= 111 && x < 234 && y >= 6 && y < 129) || p[y * 240 + x] == 0xffff);
    CHECK(stage_picture("code-large"));
    stage_close();
}

static void test_recipes(void)
{
    begin("en");
    /* One line has a mistake. It is not shown, and it is not lost. */
    stage_file("/sushi/recipes.txt", "One\tto-hex\nBad\tto-nowhere\r\nTwo\tupper\r\nThree\treverse");
    down(4);
    enter();
    down(1);
    press(OS_KEY_BACKSPACE);
    enter(); /* Keep is chosen at first. */
    CHECK_EQ(strlen(stage_file_text("/sushi/recipes.txt")), 51);
    press(OS_KEY_BACKSPACE);
    press(OS_KEY_RIGHT);
    enter();
    CHECK(file_is("/sushi/recipes.txt", "One\tto-hex\nBad\tto-nowhere\r\nThree\treverse"));
    enter(); /* Three waits for data. */
    stage_type("abc");
    enter();
    CHECK(!strcmp(served(), "cba"));
    /* A new one goes behind a line without an end. */
    enter();
    down(3);
    enter();
    stage_type("Four");
    enter();
    CHECK(file_is("/sushi/recipes.txt",
                  "One\tto-hex\nBad\tto-nowhere\r\nThree\treverse\nFour\treverse\n"));
    /* A file that is too long is not cut. */
    static char many[9000];
    int n = 0;
    while (n < 8000)
        n += snprintf(many + n, sizeof many - (size_t)n, "Recipe %d\tto-hex upper reverse\n", n);
    stage_file("/sushi/recipes.txt", many);
    enter();
    stage_type("Five");
    enter();
    CHECK(file_is("/sushi/recipes.txt", many));
    esc();
    esc();
    down(4);
    enter();
    press(OS_KEY_BACKSPACE);
    press(OS_KEY_RIGHT);
    enter();
    CHECK(file_is("/sushi/recipes.txt", many));
    stage_close();
}

/* --- The history --- */

static void test_history(void)
{
    char path[40], text[64];
    begin("en");
    for (int i = 1; i <= 200; i++) {
        snprintf(path, sizeof path, "/sushi/history/%06d.txt", i);
        snprintf(text, sizeof text, "sushi 1 to-hex\nnumber %d", i);
        stage_file(path, text);
    }
    stage_file("/sushi/history/notes.txt", "mine");
    down(2);
    enter();
    CHECK(stage_picture("history-200"));
    enter(); /* The newest is the first. */
    CHECK(!strcmp(served(), "6e756d62657220323030"));
    esc();
    /* One more, and the oldest goes. What is not a session stays. */
    stage_type("xyz");
    use("to-hex");
    esc();
    CHECK(file_is("/sushi/history/000201.txt", "sushi 1 to-hex\nxyz"));
    CHECK(!stage_file_text("/sushi/history/000001.txt"));
    CHECK(stage_file_text("/sushi/history/000002.txt"));
    CHECK(stage_file_text("/sushi/history/notes.txt"));
    CHECK_EQ(files_in("/sushi/history"), 201);
    /* Damaged ones: no first line, an operation nobody knows, no data, too much data. */
    static char huge[9000];
    memset(huge, 'x', sizeof huge - 1);
    memcpy(huge, "sushi 1 upper\n", 14);
    stage_file("/sushi/history/000202.txt", "sushi 1 upper");
    stage_file("/sushi/history/000203.txt", "sushi 1 swim\nabc");
    stage_file("/sushi/history/000204.txt", "");
    stage_file("/sushi/history/000205.txt", huge);
    stage_file("/sushi/history/000206.txt", "sushi 2 upper\nabc");
    down(2);
    enter();
    for (int i = 0; i < 5; i++) {
        enter(); /* None opens, and each can be removed. */
        if (!i)
            CHECK(stage_picture("history-damaged"));
        press(OS_KEY_BACKSPACE);
        press(OS_KEY_RIGHT);
        enter();
    }
    for (int i = 202; i <= 206; i++) {
        snprintf(path, sizeof path, "/sushi/history/%06d.txt", i);
        CHECK(!stage_file_text(path));
    }
    enter();
    CHECK(!strcmp(served(), "78797a"));
    esc();
    /* All of them, but only after a yes. */
    down(2);
    enter();
    press(OS_KEY_UP);
    enter();
    enter();
    CHECK_EQ(files_in("/sushi/history"), 201);
    enter();
    press(OS_KEY_RIGHT);
    enter();
    stage_wait(1000);
    CHECK_EQ(files_in("/sushi/history"), 1);
    stage_close();
}

/* Without a card the last session is among the saved values, and moves when there is one. */
static void test_no_card(void)
{
    static char big[1200];
    begin("en");
    stage_card_in(false);
    stage_type(note64);
    enter();
    restart();
    down(2);
    enter();
    CHECK(stage_picture("history-last"));
    enter();
    stage_card_in(true);
    CHECK(!strcmp(served(), meeting));
    esc();
    CHECK(file_is("/sushi/history/000001.txt", "sushi 1 from-base64\nU3BvdGthbmllIG8gMTg6MDA="));
    /* Left alone, it goes there with the list. */
    begin("en");
    stage_card_in(false);
    stage_type("abc");
    use("to-hex");
    esc();
    stage_card_in(true);
    down(2);
    enter();
    CHECK(file_is("/sushi/history/000001.txt", "sushi 1 to-hex\nabc"));
    CHECK_EQ(files_in("/sushi/history"), 1);
    esc();
    down(2);
    enter();
    CHECK_EQ(files_in("/sushi/history"), 1);
    esc();
    /* One that is too long is not kept, and an older one is not shown as the last. */
    memset(big, 'a', sizeof big - 1);
    stage_file("/big.txt", big);
    down(3);
    enter();
    down(1);
    enter();
    stage_card_in(false);
    use("upper");
    esc();
    down(2);
    enter();
    CHECK(stage_picture("history-no-card"));
    esc();
    /* Neither a card nor room for a value: nothing breaks. */
    stage_values_full(true);
    stage_type("abc");
    use("to-hex");
    esc();
    CHECK(stage_is_open());
    down(2);
    enter();
    CHECK(stage_picture("history-no-card"));
    stage_close();
    stage_values_full(false);
}

static void test_full_card(void)
{
    begin("en");
    stage_file("/sushi/recipes.txt", "One\tto-hex\n");
    stage_type(note64);
    enter();
    stage_card_space(0);
    enter();
    down(2);
    enter();
    CHECK(stage_picture("card-full"));
    press(OS_KEY_UP);
    press(OS_KEY_UP);
    enter();
    enter();
    CHECK(stage_picture("code-full"));
    esc();
    CHECK_EQ(files_in("/sushi"), 1); /* No empty file is left. */
    CHECK_EQ(files_in("/sushi/history"), 0);
    esc();
    esc();
    stage_card_space(1 << 20);
    down(2);
    enter();
    CHECK(file_is("/sushi/history/000001.txt", "sushi 1 from-base64\nU3BvdGthbmllIG8gMTg6MDA="));
    stage_close();
}

/* --- Files --- */

static uint8_t large[300000];

static const char *sum_of(int op, const uint8_t *p, size_t n)
{
    static char hex[129];
    static sum_t s;
    CHECK(sum_start(&s, op));
    sum_add(&s, p, n);
    sum_end(&s, hex);
    return hex;
}

static void test_files(void)
{
    begin("en");
    for (size_t i = 0; i < sizeof large; i++)
        large[i] = (uint8_t)(i * 31 >> 3);
    stage_file("/music/a.txt", "a");
    stage_file("/file10.txt", "ten");
    stage_file("/File2.txt", "two");
    stage_file("/.hidden", "x");
    stage_bytes("/large.bin", large, sizeof large);
    down(3);
    enter();
    CHECK(stage_picture("files-order"));
    down(1);
    enter();
    CHECK(!strcmp(served(), "two"));
    esc();
    /* The first bytes, */
    down(3);
    enter();
    down(2); /* The cursor is on the file from before. */
    enter();
    enter();
    enter(); /* (Bytes cannot be a code, so this row is closed.) */
    esc();
    esc();
    size_t size;
    const uint8_t *kept = stage_file_bytes("/sushi/history/000001.txt", &size);
    CHECK(!kept || size <= DATA_MAX + 100);
    /* and each sum of the whole. */
    static const int sums[] = {CRC32, MD5, SHA1, SHA256, SHA512};
    for (int i = 0; i < 5; i++) {
        down(3);
        enter();
        enter();
        down(i + 1);
        stage_wait(300);
        enter();
        stage_wait(8000);
        CHECK(!strcmp(served(), sum_of(sums[i], large, sizeof large)));
        esc();
    }
    /* A recipe that begins with a sum does not ask. */
    stage_file("/sushi/recipes.txt", "Sum\tsha256 upper\n");
    down(4);
    enter();
    enter();
    down(3);
    enter();
    enter();
    stage_wait(8000);
    char upper[65];
    strcpy(upper, sum_of(SHA256, large, sizeof large));
    for (char *p = upper; *p; p++)
        *p = (char)(*p >= 'a' ? *p - 32 : *p);
    CHECK(!strcmp(served(), upper));
    esc();
    /* A file that is another one at the end gives no sum, longer or only written again. */
    for (int longer = 0; longer < 2; longer++) {
        stage_bytes("/large.bin", large, sizeof large - 100);
        down(3);
        enter();
        enter();
        down(4);
        press(OS_KEY_ENTER);
        stage_wait(200);
        os_time_t later = {.year = 2028, .month = 5, .day = 1 + longer, .hour = 9};
        stage_time(&later);
        stage_bytes("/large.bin", large, sizeof large - (longer ? 0 : 100));
        stage_wait(8000);
        CHECK(stage_picture("file-changed"));
        stage_bytes("/large.bin", large, sizeof large);
        esc();
        stage_wait(100);
        esc();
    }
    /* Esc stops the knife. */
    down(3);
    enter();
    enter();
    down(4);
    press(OS_KEY_ENTER);
    stage_wait(100);
    esc();
    CHECK(stage_picture("large-stopped"));
    esc();
    stage_wait(100);
    esc();
    esc();
    CHECK(!stage_is_open());
    /* A folder that is gone. */
    stage_open(&app_sushi);
    down(3);
    enter();
    enter();
    CHECK(os_remove("/music/a.txt") && os_remove("/music"));
    restart();
    down(3);
    enter();
    CHECK(stage_is_open());
    down(1); /* Behind /sushi. */
    enter();
    CHECK(!strcmp(served(), "two"));
    /* Three hundred names with the longest letters. */
    for (int i = 0; i < 300; i++) {
        char path[200];
        snprintf(path, sizeof path, "/many/%03d %s.txt", i,
                 "a name that is much longer than the screen of this device is wide");
        stage_file(path, "x");
    }
    esc();
    down(3);
    enter();
    press(OS_KEY_UP);
    CHECK(stage_is_open());
    stage_close();
}

static void test_inbox(void)
{
    begin("en");
    os_entry_t e;
    CHECK(!os_look("/sushi", &e));
    down(5);
    enter();
    stage_wait(600);
    CHECK(os_look("/sushi", &e) && e.folder); /* The command on the screen works with a new card. */
    stage_file("/sushi/inbox.txt", "U3Bv");
    stage_wait(500);
    CHECK(stage_file_text("/sushi/inbox.txt"));
    stage_file("/sushi/inbox.txt", note64); /* It is still growing. */
    stage_wait(500);
    CHECK(stage_file_text("/sushi/inbox.txt"));
    stage_wait(600);
    CHECK(!stage_file_text("/sushi/inbox.txt"));
    enter();
    CHECK(!strcmp(served(), meeting));
    esc();
    /* Looked at and left, it is in the history. */
    int before = files_in("/sushi/history");
    stage_file("/sushi/inbox.txt", "only here");
    down(5);
    enter();
    stage_wait(1100);
    esc();
    CHECK(!stage_file_text("/sushi/inbox.txt"));
    CHECK_EQ(files_in("/sushi/history"), before + 1);
    down(2);
    enter();
    enter();
    CHECK(!strcmp(served(), "only here"));
    esc();
    /* With no room on the card it stays where it is. */
    stage_file("/sushi/inbox.txt", "no room");
    stage_card_space(0);
    down(5);
    enter();
    stage_wait(1100);
    esc();
    CHECK(file_is("/sushi/inbox.txt", "no room"));
    CHECK_EQ(files_in("/sushi/history"), before + 1);
    stage_card_space(1 << 20);
    CHECK(os_remove("/sushi/inbox.txt"));
    /* A larger one stays where it is, for its sums. */
    stage_bytes("/sushi/inbox.txt", large, 20000);
    down(5);
    enter();
    stage_wait(1100);
    down(1);
    stage_wait(300);
    enter();
    stage_wait(2000);
    CHECK(!strcmp(served(), sum_of(CRC32, large, 20000)));
    size_t size;
    CHECK(stage_file_bytes("/sushi/inbox.txt", &size) && size == 20000);
    stage_close();
}

/* What comes from nothing but the clock. The rest needs the system's random numbers. */
static void test_make(void)
{
    begin("en");
    stage_sushi(false);
    stage_time(&(os_time_t){.year = 2026, .month = 12, .day = 29, .hour = 13, .zone = 60});
    down(1);
    enter();
    down(7);
    enter();
    CHECK(!strcmp(served(), "1798545600"));
    esc();
    CHECK(file_is("/sushi/history/000001.txt", "sushi 1 \n1798545600"));
    stage_time(NULL);
    down(1);
    enter();
    down(7);
    stage_wait(300);
    CHECK(stage_picture("no-time"));
    enter(); /* There is nothing to take. */
    esc();
    CHECK_EQ(files_in("/sushi/history"), 1);
    down(1);
    enter();
    down(6);
    press(OS_KEY_RIGHT);
    enter();
    restart(); /* The size stays. */
    down(1);
    enter();
    down(6);
    stage_wait(300);
    CHECK(stage_picture("lorem"));
    stage_close();
    stage_sushi(true);
}

/* --- Whatever happens --- */

/* Every file of the history can be read back. */
static void check_sessions(void)
{
    bool folder;
    const void *data;
    size_t size;
    const char *path;
    for (int at = 0; (path = stage_card_next(&at, &folder, &data, &size));)
        if (!folder && !strncmp(path, "/sushi/history/", 15)) {
            step_t step[STEPS_MAX];
            const char *p = data, *end = size ? memchr(p, '\n', size) : NULL;
            bool whole = end && end - p >= 8 && !memcmp(p, "sushi 1 ", 8) &&
                         recipe_read(p + 8, (size_t)(end - p) - 8, step) >= 0 &&
                         size > (size_t)(end - p) + 1;
            if (!whole)
                printf("%s is damaged\n", path);
            CHECK(whole);
        }
}

/* The same way through the app, with the card gone after each of its keys in turn. */
static void test_card_out(void)
{
    static const unsigned keys[] = {
        'a', 'b', OS_KEY_TAB, 'h', 'e', 'x', OS_KEY_ENTER, OS_KEY_ENTER, OS_KEY_ENTER, OS_KEY_ENTER,
        OS_KEY_ESC, OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_ENTER, OS_KEY_DOWN, OS_KEY_ENTER, 'm', OS_KEY_ENTER,
        OS_KEY_ESC, OS_KEY_ESC, OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_ENTER, OS_KEY_BACKSPACE, OS_KEY_ESC,
        OS_KEY_ENTER, OS_KEY_ESC, OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_ENTER, OS_KEY_UP,
        OS_KEY_ENTER, OS_KEY_DOWN, OS_KEY_ENTER, 0, 0, OS_KEY_ESC, OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_DOWN,
        OS_KEY_DOWN, OS_KEY_ENTER, OS_KEY_BACKSPACE, OS_KEY_RIGHT, OS_KEY_ENTER, OS_KEY_ESC,
        OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_ENTER, 0, 0,
    };
    enum { KEYS = sizeof keys / sizeof *keys };
    for (int out = 0; out < KEYS; out++)
        for (int back = 0; back < 2; back++) {
            begin("en");
            stage_file("/a.txt", "abc");
            stage_file("/sushi/recipes.txt", "One\tto-hex\n");
            stage_bytes("/large.bin", large, 100000);
            for (int i = 0; i < KEYS && stage_is_open(); i++) {
                if (keys[i])
                    press(keys[i]);
                else
                    stage_wait(500);
                if (i == out)
                    stage_card_in(false);
                if (back && i == out + 3)
                    stage_card_in(true);
                stage_wait(20);
            }
            stage_card_in(true);
            for (int i = 0; i < 12 && stage_is_open(); i++) {
                esc();
                stage_wait(50);
            }
            CHECK(!stage_is_open());
            check_sessions();
            const char *t = stage_file_text("/sushi/recipes.txt");
            CHECK(t && (!*t || strchr(t, '\t')));
        }
}

/* Every way here ends after some twenty writes. */
static bool more_cuts(int cut)
{
    if (cut <= 60)
        return true;
    printf("the app never stops writing\n");
    test_failures++;
    return false;
}

/* The power goes at each write in turn, while a session and then a recipe are written again. After it
 * the old one is there or the new one, whole. */
static void test_power(void)
{
    static const char *const recipes = "One\tto-hex\n";
    int olds = 0, news = 0, last = 0;
    for (int cut = 1; !last && more_cuts(cut); cut++) {
        begin("en");
        stage_type("abc");
        use("to-hex");
        esc();
        stage_close();
        stage_open(&device);
        down(2);
        enter();
        enter();
        use("rev");
        power = cut;
        esc();
        last = power > 0;
        power = 0; /* Closing writes nothing any more. */
        stage_close();
        power = -1;
        stage_open(&device);
        down(2);
        enter();
        enter();
        const char *got = served();
        bool old = !strcmp(got, "616263"), new = !strcmp(got, "362616");
        CHECK(old || new);
        CHECK(!last || new);
        olds += old;
        news += new;
        esc();
        check_sessions();
        CHECK_EQ(files_in("/sushi/history"), 1);
        stage_close();
    }
    CHECK(olds > 2 && news > 0);
    olds = news = last = 0;
    for (int cut = 1; !last && more_cuts(cut); cut++) {
        begin("en");
        stage_file("/sushi/recipes.txt", recipes);
        stage_close();
        stage_open(&device);
        stage_type("abc");
        use("upper");
        enter();
        down(3);
        enter();
        stage_type("Two");
        power = cut;
        enter();
        last = power > 0;
        power = 0;
        stage_close();
        power = -1;
        stage_open(&device);
        down(4);
        enter();
        const app_t *a = inside;
        CHECK(!a->examples && (a->count == 1 || a->count == 2));
        const char *t = stage_file_text("/sushi/recipes.txt");
        CHECK(t && !strncmp(t, recipes, strlen(recipes)));
        CHECK(!stage_file_text("/sushi/recipes.new"));
        olds += a->count == 1;
        news += a->count == 2;
        stage_close();
    }
    CHECK(olds > 2 && news > 0);
    /* What a computer sent is in its file or in the history, whole, and perhaps in both. */
    int both = 0;
    last = 0;
    for (int cut = 1; !last && more_cuts(cut); cut++) {
        begin("en");
        stage_close();
        stage_open(&device);
        stage_file("/sushi/inbox.txt", "only here");
        down(5);
        power = cut;
        enter();
        stage_wait(1100);
        last = power > 0;
        power = 0;
        stage_close();
        power = -1;
        stage_open(&device);
        down(2);
        enter();
        const char *kept = stage_file_text("/sushi/history/000001.txt");
        bool there = kept && !strcmp(kept, "sushi 1 \nonly here");
        bool waits = stage_file_text("/sushi/inbox.txt") != NULL;
        CHECK(there || waits);
        both += there && waits;
        CHECK(!last || (there && !waits));
        stage_close();
    }
    CHECK(both > 0);
}

/* Any keys, in any order. The sanitizers and the stage look at what happens. */
static void test_anything(uint32_t seed, int turns)
{
    static const unsigned keys[] = {OS_KEY_ENTER, OS_KEY_ENTER,     OS_KEY_ENTER, OS_KEY_UP, OS_KEY_DOWN,
                                    OS_KEY_DOWN,  OS_KEY_LEFT,      OS_KEY_RIGHT, ' ',       OS_KEY_TAB,
                                    OS_KEY_ESC,   OS_KEY_BACKSPACE, 'a',          'x',       '7',
                                    '=',          0x105,            0x436,        '\'',      'U'};
    static const char *const languages[] = {"en", "pl", "ru"};
    uint32_t r = seed;
    begin(languages[seed % 3]);
    stage_file("/a.txt", note64);
    stage_file("/b/c.txt", packed);
    stage_bytes("/large.bin", large, 50000);
    for (int i = 0; i < turns; i++) {
        r = r * 1664525 + 1013904223;
        unsigned pick = r >> 16;
        if (pick % 97 == 0)
            stage_card_in(pick & 256);
        else if (pick % 101 == 0)
            stage_card_space(pick & 256 ? 0 : 1 << 20);
        else if (pick % 103 == 0)
            stage_values_full(pick & 256);
        else if (pick % 107 == 0)
            stage_peer(pick & 256 ? "" : "Laptop");
        else if (pick % 109 == 0 && files_in("/sushi") < 100) {
            stage_card_in(true);
            stage_card_space(1 << 20);
            stage_file("/sushi/inbox.txt", pick & 256 ? "7a" : packed);
        } else if (pick % 7 == 0)
            stage_wait(pick % 700);
        else
            stage_press(keys[pick / 8 % (sizeof keys / sizeof *keys)], pick % 41 ? 0 : OS_FN);
        if (!stage_is_open())
            stage_open(&app_sushi);
    }
    stage_values_full(false);
    stage_peer("");
    stage_close();
}

#include "typing_test.h"

int main(void)
{
    device = app_there;
    device.open = seen_open;
    device.draw = slow_draw;
    device.key = slow_key;
    test_widths();
    test_screens("pl", PL);
    test_screens("en", EN);
    test_screens("ru", RU);
    test_screens("es", ES);
    test_screens("fr", FR);
    test_screens("de", DE);
    test_unpack();
    test_steps();
    test_nothing();
    test_belt();
    test_serve();
    test_rows();
    test_code();
    test_recipes();
    test_history();
    test_no_card();
    test_full_card();
    test_files();
    test_inbox();
    test_make();
    test_card_out();
    test_power();
    for (uint32_t seed = 1; seed <= 6; seed++)
        test_anything(seed, 2000);
    test_system();
    TEST_END();
}
