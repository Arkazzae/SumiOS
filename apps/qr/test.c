#include <string.h>

#include "qr.h"
#include "stage/stage.h"
#include "test.h"
#include "words.h"

extern const os_app_t app_qr;

static qr_t q;

/* --- The encoder --- */

static void row_of(int y, char *out)
{
    for (int x = 0; x < q.size; x++)
        out[x] = qr_dark(&q, x, y) ? '#' : '.';
    out[q.size] = 0;
}

static bool matrix_is(const char *const *rows)
{
    char row[QR_SIZE_MAX + 1];
    for (int y = 0; y < q.size; y++) {
        row_of(y, row);
        if (strcmp(row, rows[y])) {
            printf("row %d is %s\n", y, row);
            return false;
        }
    }
    return true;
}

static void encoder(void)
{
    /* The example of the standard, 01234567 as 1-M: its data and error correction codewords. */
    static const uint8_t example[26] = {0x10, 0x20, 0x0C, 0x56, 0x61, 0x80, 0xEC, 0x11, 0xEC,
                                        0x11, 0xEC, 0x11, 0xEC, 0x11, 0xEC, 0x11, 0xA5, 0x24,
                                        0xD4, 0xC1, 0xED, 0x36, 0xC7, 0x87, 0x2C, 0x55};
    CHECK(qr_encode(&q, "01234567", 8, 1, QR_M, 2));
    CHECK(!memcmp(q.codewords, example, sizeof example));
    static const char *const one_m[] = {
        "#######..#.##.#######", "#.....#..####.#.....#", "#.###.#.#.....#.###.#",
        "#.###.#.##....#.###.#", "#.###.#.#.###.#.###.#", "#.....#.#...#.#.....#",
        "#######.#.#.#.#######", "........#..##........", "#.#####..#..#.#####..",
        "...#.#.##.#.#..#.##..", "..#...##.#.#.#..#####", "....#....#.....####..",
        "...######..#.#..#....", "........#.#####..##..", "#######..##.#.##.....",
        "#.....#.#.#####...#.#", "#.###.#.#...#..#.##..", "#.###.#.##..#..#.....",
        "#.###.#.#.##.#..#.#..", "#.....#........##.##.", "#######.####.#..#.#..",
    };
    CHECK(matrix_is(one_m));

    /* Alphanumeric, and the mask with the lowest penalty. */
    static const char *const hello[] = {
        "#######...#.#.#######", "#.....#.....#.#.....#", "#.###.#.#.#...#.###.#",
        "#.###.#.....#.#.###.#", "#.###.#..#.##.#.###.#", "#.....#..###..#.....#",
        "#######.#.#.#.#######", "........#.#..........", "###.#####.#.###...#..",
        "###.##..#.##....#...#", "###.#.##.###..#.##...", "#..##..#.#.###.#.###.",
        "...#####.###..###.#.#", "........#.#...#...#.#", "#######.#...#..#.##..",
        "#.....#.#.#...##.#...", "#.###.#.##..#.#######", "#.###.#...##.#.#...#.",
        "#.###.#.#.##.###.#..#", "#.....#.#..###...#.##", "#######.#.##.###....#",
    };
    CHECK(qr_encode(&q, "HELLO WORLD", 11, 1, QR_L, -1));
    CHECK(matrix_is(hello));

    /* Version information from version 7: 000111 110010010100 next to the bottom left finder. */
    CHECK(qr_encode(&q, "7", 1, 7, QR_M, 0));
    unsigned info = 0;
    for (int i = 17; i >= 0; i--)
        info = info << 1 | qr_dark(&q, i / 3, q.size - 11 + i % 3);
    CHECK_EQ(info, 0x07C94);

    /* Exactly the capacity fits, one more does not. 367 bytes or 883 digits at 12-L. */
    char text[1100];
    memset(text, 'a', sizeof text);
    CHECK(qr_encode(&q, text, 367, 12, QR_L, -1));
    CHECK(!qr_encode(&q, text, 368, 12, QR_L, -1));
    memset(text, '7', sizeof text);
    CHECK(qr_encode(&q, text, 883, 12, QR_L, -1));
    CHECK(!qr_encode(&q, text, 884, 12, QR_L, -1));
    CHECK_EQ(qr_bits("AB1", 3, 9), 4 + 9 + 11 + 6);
    CHECK_EQ(qr_bits("AB1", 3, 10), 4 + 11 + 11 + 6);
    CHECK_EQ(qr_bits("1234", 4, 1), 4 + 10 + 10 + 4);
    CHECK_EQ(qr_bits("ab", 2, 10), 4 + 16 + 16);

    /* Random texts of every length decode to a symbol of the right shape at every mask. */
    stage_random(7);
    for (int i = 0; i < 300; i++) {
        size_t n = os_random() % 300 + 1;
        for (size_t k = 0; k < n; k++)
            text[k] = (char)(os_random() % 255 + 1);
        int version = (int)(os_random() % 12) + 1, mask = (int)(os_random() % 9) - 1;
        bool fits = qr_bits(text, n, version) <= qr_room(version, QR_L);
        CHECK(qr_encode(&q, text, n, version, QR_L, mask) == fits);
        CHECK(!fits || (q.size == 17 + 4 * version && qr_dark(&q, 8, q.size - 8)));
    }
}

/* --- The app --- */

static void keys(unsigned code, int times)
{
    for (int i = 0; i < times; i++)
        stage_press(code, 0);
}

static bool dark(const uint16_t *p, int x, int y)
{
    return p[y * GFX_W + x] == 0;
}

/* True when the screen shows a code of exactly `text`, read module by module. */
static bool shows(const char *text)
{
    const uint16_t *p = stage_pixels();
    int left = GFX_W, top = GFX_H, right = -1, bottom = -1;
    bool full = true; /* Without a title the code is all there is. */
    for (int y = 10; y < 26; y++)
        for (int x = 12; x < 30; x++)
            full &= !dark(p, x, y);
    for (int y = 0; y < GFX_H; y++)
        for (int x = full ? 0 : 96; x < GFX_W; x++)
            if (dark(p, x, y) && (full || x >= 200 || y < 8 || y > 127)) {
                top = y < top ? y : top;
                bottom = y > bottom ? y : bottom;
                right = x > right ? x : right;
                left = full && x < left ? x : left;
            }
    int side = bottom - top + 1;
    left = full ? left : right + 1 - side;
    for (int version = 1; version <= QR_VERSION_MAX; version++) {
        int n = 17 + 4 * version, px = side / n;
        if (side % n || px < 2)
            continue;
        for (int level = QR_L; level <= QR_M; level++) {
            bool same = qr_encode(&q, text, strlen(text), version, level, -1);
            for (int y = 0; y < n && same; y++)
                for (int x = 0; x < n && same; x++)
                    same =
                        dark(p, left + x * px + px / 2, top + y * px + px / 2) == qr_dark(&q, x, y);
            if (same)
                return true;
        }
    }
    return false;
}

static size_t saved(const char *name)
{
    uint8_t value[1024];
    return os_load(name, value, sizeof value);
}

static void start(const char *language)
{
    if (stage_is_open())
        stage_close();
    stage_forget();
    stage_language(language);
    stage_open(&app_qr);
}

/* Nothing saved: the app is ready to type, and the kind follows the text until Tab picks one. */
static void first_code(void)
{
    start("en");
    CHECK(stage_typing());
    CHECK(stage_picture("empty"));

    stage_type("example.org/menu/today");
    CHECK(stage_picture("link"));
    CHECK(shows("https://example.org/menu/today"));

    /* What was drawn in parts is what a whole new picture shows. */
    stage_close();
    stage_open(&app_qr);
    CHECK(stage_picture("link"));

    keys(OS_KEY_BACKSPACE, 6);
    stage_type(" or later");
    CHECK(shows("example.org/menu or later"));
    keys(OS_KEY_BACKSPACE, 9);
    stage_type("\n");
    CHECK(!stage_typing());
    CHECK(shows("https://example.org/menu"));
    CHECK(saved("ca") > 0);

    /* Space shows only the code, any key goes back. */
    stage_press(' ', 0);
    CHECK(stage_picture("large"));
    CHECK(shows("https://example.org/menu"));
    stage_press('x', 0);
    CHECK(shows("https://example.org/menu"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK(!stage_typing());
    CHECK(stage_picture("one"));

    /* Enter held down opens the code once. */
    stage_hold(OS_KEY_ENTER, 1000);
    CHECK(shows("https://example.org/menu"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
}

static void kinds(void)
{
    start("en");
    stage_type("Garden Cafe");
    CHECK(shows("Garden Cafe"));

    /* Tab keeps the text and goes through the kinds. */
    stage_press(OS_KEY_TAB, 0);
    CHECK(shows("https://Garden Cafe"));
    stage_press(OS_KEY_TAB, 0);
    CHECK(stage_picture("wifi-name"));
    CHECK(shows("WIFI:T:nopass;S:Garden Cafe;;"));
    stage_type("\nbig; \"green\": tea\\");
    CHECK(shows("WIFI:T:WPA;S:Garden Cafe;P:big\\; \\\"green\\\"\\: tea\\\\;;"));

    /* Backspace in an empty field goes back to the one before. */
    keys(OS_KEY_BACKSPACE, 20);
    CHECK(shows("WIFI:T:nopass;S:Garden Caf;;"));
    stage_type("e\n\n");
    CHECK(stage_picture("open-network"));

    stage_press(OS_KEY_ESC, 0);
    stage_type("Zofia Nowak");
    keys(OS_KEY_TAB, 3);
    stage_type("\n+48 600 100 200\n");
    CHECK(stage_picture("contact"));
    stage_type("zofia@example.com\n");
    CHECK(shows("BEGIN:VCARD\nVERSION:3.0\nN:Nowak;Zofia\nFN:Zofia Nowak\nTEL:+48 600 100 200\n"
                "EMAIL:zofia@example.com\nEND:VCARD"));

    /* A key other than Space, Enter and Esc changes a saved code. Up and Down move between the
     * fields. */
    stage_type("ł");
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_type(", PhD");
    stage_press(OS_KEY_UP, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("contact-edit"));
    CHECK(shows("BEGIN:VCARD\nVERSION:3.0\nN:Nowakł;Zofia\nFN:Zofia Nowakł\nTEL:+48 600 100 20\n"
                "EMAIL:zofia@example.com\\, PhD\nEND:VCARD"));
    stage_press(OS_KEY_ESC, 0);

    stage_type("20261217");
    CHECK(shows("20261217"));
    stage_type("\n");
    CHECK(stage_picture("numbers"));
    CHECK(!stage_typing());
}

static void too_long(void)
{
    char text[400];
    start("en");
    memset(text, 'a', 380);
    text[380] = 0;
    stage_type(text);
    CHECK(stage_picture("too-long"));
    keys(OS_KEY_BACKSPACE, 13);
    text[367] = 0;
    CHECK(shows(text));

    /* At 2 px a module the text column is narrow. Saving keeps a text that is too long. */
    stage_type("bb\n");
    stage_press(' ', 0);
    CHECK(stage_picture("too-long-saved"));

    start("pl");
    memset(text, 'a', 366);
    strcpy(text + 366, "żż");
    stage_type(text);
    CHECK(stage_picture("too-long-pl"));

    /* 340 bytes fit only at 12-L, 2 px a module. */
    start("en");
    memset(text, 'b', 340);
    text[340] = 0;
    stage_type(text);
    stage_type("\n");
    CHECK(stage_picture("dense"));
    CHECK(shows(text));
    stage_press(' ', 0);
    CHECK(stage_picture("dense-large"));
}

static void list(void)
{
    char name[32];
    start("en");
    for (int i = 0; i < 16; i++) {
        snprintf(name, sizeof name, "Locker %d\n", i + 1);
        stage_type(name);
        stage_press(OS_KEY_ESC, 0);
    }
    CHECK(stage_picture("full"));
    stage_type("more");
    CHECK(!stage_typing());

    /* The question replaces the row, with Keep chosen. Esc and Enter keep the code, Delete chosen
     * with Right and Enter deletes it. */
    keys(OS_KEY_UP, 2);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(stage_picture("delete"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_is_open());
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(saved("cn") > 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("delete-chosen"));
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(saved("cn"), 0);

    /* Room again: the new code takes the free place and goes to the end of the list. */
    stage_type("Locker 17\n");
    CHECK(saved("cn") > 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("added"));

    /* It opens where it was, the list and the code being typed. */
    stage_close();
    stage_open(&app_qr);
    CHECK(stage_picture("added"));
    stage_press(OS_KEY_ENTER, 0);
    stage_type("ż");
    keys(OS_KEY_TAB, 2);
    stage_close();
    stage_open(&app_qr);
    CHECK(stage_typing());
    CHECK(shows("WIFI:T:nopass;S:Locker 17ż;;"));
    stage_type("\n");
    stage_close();
    stage_open(&app_qr);
    CHECK(stage_typing());
    stage_type("pass\n");
    stage_close();
    stage_open(&app_qr);
    CHECK(!stage_typing());
    CHECK(shows("WIFI:T:WPA;S:Locker 17ż;P:pass;;"));

    /* Deleting every code leaves the app ready to type. */
    stage_press(OS_KEY_ESC, 0);
    for (int i = 0; i < 16; i++) {
        stage_press(OS_KEY_BACKSPACE, 0);
        stage_press(OS_KEY_RIGHT, 0);
        stage_press(OS_KEY_ENTER, 0);
    }
    CHECK(stage_typing());
    CHECK(stage_picture("empty"));
}

/* Saved values from an older version or a broken flash are left out, never trusted. */
/* A code that was being typed when the list filled up cannot be saved. The first Esc says so, the
 * second one leaves it. */
static void not_saved(void)
{
    start("en");
    stage_type("extra");
    stage_close();
    for (int slot = 0; slot < 16; slot++) {
        char name[] = {'c', (char)('a' + slot), 0};
        os_save(name, "\1\3\0\0full\0\0\0", 12);
    }
    stage_open(&app_qr);
    CHECK(shows("extra"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_picture("not-saved"));
    CHECK(stage_typing());
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_typing());
    CHECK(stage_is_open());
}

static void broken_values(void)
{
    static const uint8_t good[] = {1, 3, 5, 0, 'O', 'k', 0, 0, 0, 0};
    uint8_t junk[1024];
    start("en");
    stage_close();
    stage_random(99);
    for (int round = 0; round < 300; round++) {
        stage_forget();
        os_save("ca", good, sizeof good);
        for (int i = 0; i < 6; i++) {
            size_t n = os_random() % sizeof junk;
            for (size_t k = 0; k < n; k++)
                junk[k] = (uint8_t)os_random();
            if (os_random() % 2) {
                memcpy(junk, good, n < sizeof good ? n : sizeof good);
                junk[0] = 1;
            }
            char name[3] = {'c', (char)('b' + os_random() % 15), 0};
            os_save(os_random() % 3 ? name : "place", junk, n);
        }
        stage_open(&app_qr);
        stage_press(OS_KEY_DOWN, 0);
        stage_press(OS_KEY_ENTER, 0);
        stage_close();
    }

    /* Cut off at every length. */
    for (size_t n = 0; n <= sizeof good; n++) {
        stage_forget();
        os_save("ca", good, n);
        stage_open(&app_qr);
        CHECK_EQ(stage_typing(), n != sizeof good);
        stage_close();
    }
}

/* The keys that type `text` in Russian, one letter at a time. */
static void cyrillic(const char *text)
{
    for (const char *end = text + strlen(text); text < end;)
        stage_press(gfx_utf8(&text, end), 0);
}

/* Cyrillic goes into the code as UTF-8, and a letter is one character of the limit. */
static void russian(void)
{
    start("ru");
    cyrillic("Привет, мирр");
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(shows("Привет, мир"));
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_typing());

    /* The first letter in the list, where ж б ю are arrows. */
    cyrillic("ж");
    cyrillic("пример.рф/меню");
    CHECK(shows("https://пример.рф/меню"));
    stage_press(OS_KEY_ENTER, 0);
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(!stage_typing());
    stage_press(OS_KEY_ESC, 0);
    CHECK(stage_typing());

    cyrillic("Анна Щукина");
    keys(OS_KEY_TAB, 3);
    CHECK(shows("BEGIN:VCARD\nVERSION:3.0\nN:Щукина;Анна\nFN:Анна Щукина\nEND:VCARD"));
    stage_press(OS_KEY_ESC, 0);

    /* 367 bytes fit, so 183 letters do and the next one is too many. */
    char text[2 * 183 + 1] = "";
    for (int i = 0; i < 183; i++) {
        cyrillic("ы");
        strcat(text, "ы");
    }
    CHECK(shows(text));
    cyrillic("ы");
    CHECK(!shows(text));
    stage_press(OS_KEY_BACKSPACE, 0);
    CHECK(shows(text));
}

/* Any key on any screen, many times over. */
static void random_keys(void)
{
    static const unsigned codes[] = {OS_KEY_UP,    OS_KEY_DOWN, OS_KEY_LEFT, OS_KEY_RIGHT,
                                     OS_KEY_ENTER, OS_KEY_ESC,  OS_KEY_TAB,  OS_KEY_BACKSPACE,
                                     ' ',          'a',         'Z',         '7',
                                     0x17C,        0xF3};
    start("pl");
    stage_random(3);
    for (int i = 0; i < 3000; i++) {
        if (!stage_is_open())
            stage_open(&app_qr);
        unsigned code = codes[os_random() % (sizeof codes / sizeof *codes)];
        stage_press(code, code > 127 && code < OS_KEY_UP ? OS_ALT : 0);
    }
    CHECK(stage_drawn() > 0);
}

/* Every text has room where it stands. */
static void words(void)
{
    /* 84 px in an empty field, and 81 beside a code of version 6, the widest one but for long
     * texts. */
    static const text_place_t places[] = {
        {TEXT_ADDRESS, OS_FONT_14, 84, 0},
        {TEXT_NAME, OS_FONT_15_BOLD, 84, 0},
        {TEXT_PASSWORD, OS_FONT_14, 84, 0},
        {TEXT_PHONE, OS_FONT_14, 84, 0},
        {TEXT_EMAIL, OS_FONT_14, 84, 0},
        {TEXT_NO_PASSWORD, OS_FONT_14, 81, 0},
        {TEXT_LINK, OS_FONT_19_BOLD, 81, 0},
        {TEXT_WIFI, OS_FONT_19_BOLD, 81, 0},
        {TEXT_CONTACT, OS_FONT_19_BOLD, 81, 0},
        {TEXT_TEXT, OS_FONT_19_BOLD, 81, 0},
        {TEXT_TAB_KIND, OS_FONT_12, 81, 0},
        {TEXT_TOO_MANY, OS_FONT_14, 130, 0},
    };
    WORDS_FIT(places);
    static const text_place_t saved[] = {{TEXT_NOT_SAVED, OS_FONT_12, 81, 0}};
    WORDS_FIT_BUT("ru", saved);
    both_fit(TEXT_TITLE, OS_FONT_19_BOLD, TEXT_TYPE_TO_ADD, OS_FONT_12, 216);
    both_fit(TEXT_TITLE, OS_FONT_19_BOLD, TEXT_NO_ROOM, OS_FONT_12, 216);
    for (int l = 0; l < TEXT_LANGUAGES; l++) {
        const char *lang = text_codes[l];
        CHECK(fits(lang, text_in(lang, TEXT_TYPE_TO_ADD), OS_FONT_12, 140, 0));
        CHECK(fits(lang, text_in(lang, TEXT_NO_ROOM), OS_FONT_12, 140, 0));
        /* The question beside its two answers. */
        int answers = text_wide(text_in(lang, TEXT_KEEP), OS_FONT_12_BOLD) +
                      text_wide(text_in(lang, TEXT_DELETE_IT), OS_FONT_12_BOLD) + 28;
        CHECK(fits(lang, text_in(lang, TEXT_DELETE), OS_FONT_15_BOLD, 208 - answers, 0));
        char line[48];
        text_too_long(lang, line, sizeof line, 999);
        CHECK(fits(lang, line, OS_FONT_15_BOLD, 130, 0));
    }
    for (int i = 0; i < LANGUAGES; i++) /* It is too long in English and in Polish. */
        CHECK(fits(languages[i], text_in(languages[i], TEXT_NETWORK), OS_FONT_15_BOLD, 84, 0));
}

int main(void)
{
    encoder();
    first_code();
    kinds();
    too_long();
    list();
    not_saved();
    broken_values();
    random_keys();
    russian();

    /* The approved screens, in Polish. */
    start("pl");
    stage_type("Dom");
    keys(OS_KEY_TAB, 2);
    stage_type("\nkolorowe ryby\n");
    CHECK(stage_picture("wifi-pl"));
    stage_press(OS_KEY_ESC, 0);
    stage_type("github.com/Arkazzae/sumios");
    CHECK(stage_picture("link-pl"));
    keys(OS_KEY_BACKSPACE, 7);
    stage_type("\n");
    stage_press(OS_KEY_ESC, 0);
    stage_type("Wizytówka");
    keys(OS_KEY_TAB, 3);
    stage_type("\n\n\n");
    stage_press(OS_KEY_ESC, 0);
    stage_type("Kod do bramy\n");
    stage_press(OS_KEY_ESC, 0);
    keys(OS_KEY_UP, 3);
    CHECK(stage_picture("list-pl"));
    stage_press(OS_KEY_BACKSPACE, 0);
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("delete-pl"));
    words();
    TEST_END();
}
