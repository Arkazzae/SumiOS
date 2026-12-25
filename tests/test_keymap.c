#include "system/keymap.h"
#include "test.h"

#include <string.h>

static os_key_t last;

static bool event(keymap_t *m, int row, int column, bool down, int64_t now)
{
    return keymap_event(m, (key_event_t){(uint8_t)(row * 14 + column), down}, now, &last);
}

/* Presses and releases one key and gives what the press meant. */
static unsigned tap(keymap_t *m, int row, int column)
{
    if (!event(m, row, column, true, 0))
        return 0;
    unsigned code = last.code;
    CHECK(event(m, row, column, false, 0));
    CHECK_EQ(last.code, code);
    CHECK_EQ(last.kind, OS_RELEASE);
    return code;
}

static void legends(void)
{
    /* From the table in docs/hardware.md, section 4.2. */
    keymap_t m = {0};
    CHECK_EQ(tap(&m, 0, 1), '1');
    CHECK_EQ(tap(&m, 1, 1), 'q');
    CHECK_EQ(tap(&m, 1, 13), '\\');
    CHECK_EQ(tap(&m, 2, 12), '\'');
    CHECK_EQ(tap(&m, 3, 13), ' ');
    CHECK_EQ(tap(&m, 0, 13), OS_KEY_BACKSPACE);
    CHECK_EQ(tap(&m, 1, 0), OS_KEY_TAB);
    CHECK_EQ(tap(&m, 2, 13), OS_KEY_ENTER);
    CHECK_EQ(tap(&m, 0, 0), OS_KEY_ESC);
    CHECK_EQ(tap(&m, 2, 11), OS_KEY_UP);
    CHECK_EQ(tap(&m, 3, 10), OS_KEY_LEFT);
    CHECK_EQ(tap(&m, 3, 11), OS_KEY_DOWN);
    CHECK_EQ(tap(&m, 3, 12), OS_KEY_RIGHT);

    /* Modifiers mean nothing by themselves. */
    for (int i = 0; i < 2; i++) {
        CHECK(!event(&m, 2, 0, i == 0, 0));
        CHECK(!event(&m, 2, 1, i == 0, 0));
        CHECK(!event(&m, 3, 0, i == 0, 0));
        CHECK(!event(&m, 3, 1, i == 0, 0));
        CHECK(!event(&m, 3, 2, i == 0, 0));
    }
    CHECK_EQ(m.held, 0);
    CHECK(!keymap_event(&m, (key_event_t){KEY_COUNT, true}, 0, &last));
}

static void modifiers(void)
{
    keymap_t m = {0};
    event(&m, 2, 1, true, 0); /* Shift */
    CHECK_EQ(tap(&m, 1, 1), 'Q');
    CHECK_EQ(last.held, OS_SHIFT);
    CHECK_EQ(tap(&m, 0, 2), '@');
    CHECK_EQ(tap(&m, 2, 11), OS_KEY_UP);
    event(&m, 2, 0, true, 0); /* Fn as well, and nothing else: Caps on */
    event(&m, 2, 0, false, 0);
    CHECK(m.caps);
    event(&m, 2, 1, false, 0);
    CHECK_EQ(tap(&m, 1, 1), 'Q');
    CHECK_EQ(tap(&m, 0, 2), '2'); /* Caps only changes letters. */
    event(&m, 2, 1, true, 0);
    CHECK_EQ(tap(&m, 1, 1), 'q');
    event(&m, 2, 0, true, 0);
    CHECK_EQ(tap(&m, 0, 0), '~'); /* Another key in between: Caps stays */
    event(&m, 2, 0, false, 0);
    CHECK(m.caps);
    event(&m, 2, 0, true, 0);
    event(&m, 2, 1, false, 0); /* Caps off */
    CHECK(!m.caps);
    CHECK_EQ(tap(&m, 0, 0), '`');
    CHECK_EQ(tap(&m, 0, 13), OS_KEY_DELETE);
    CHECK_EQ(last.held, OS_FN);
    event(&m, 2, 0, false, 0);
    event(&m, 3, 0, true, 0);
    CHECK_EQ(tap(&m, 1, 1), 'q');
    CHECK_EQ(last.held, OS_CTRL);
}

/* Alt gives the Polish letters, Shift and Caps their capitals, and other letters stay plain. */
static void accents(void)
{
    keymap_t m = {0};
    event(&m, 3, 2, true, 0);
    CHECK_EQ(tap(&m, 2, 2), 0x105); /* ą */
    CHECK_EQ(tap(&m, 3, 4), 0x17a); /* ź */
    CHECK_EQ(tap(&m, 3, 3), 0x17c); /* ż */
    CHECK_EQ(tap(&m, 1, 9), 0xf3);  /* ó */
    CHECK_EQ(tap(&m, 1, 1), 'q');
    CHECK_EQ(last.held, OS_ALT);
    CHECK_EQ(tap(&m, 0, 1), '1');
    event(&m, 2, 1, true, 0);
    CHECK_EQ(tap(&m, 1, 9), 0xd3);   /* Ó */
    CHECK_EQ(tap(&m, 2, 10), 0x141); /* Ł */
    event(&m, 2, 1, false, 0);
    m.caps = true;
    CHECK_EQ(tap(&m, 1, 3), 0x118); /* Ę */
    event(&m, 3, 2, false, 0);
    CHECK_EQ(tap(&m, 1, 3), 'E');
}

static void typing(void)
{
    keymap_t m = {.typing = true};
    CHECK_EQ(tap(&m, 2, 11), ';');
    CHECK_EQ(tap(&m, 3, 10), ',');
    CHECK_EQ(tap(&m, 3, 11), '.');
    CHECK_EQ(tap(&m, 3, 12), '/');
    CHECK_EQ(tap(&m, 0, 0), OS_KEY_ESC);
    event(&m, 2, 1, true, 0);
    CHECK_EQ(tap(&m, 3, 12), '?');
    event(&m, 2, 1, false, 0);
    event(&m, 2, 0, true, 0);
    CHECK_EQ(tap(&m, 2, 11), OS_KEY_UP);
    CHECK_EQ(tap(&m, 3, 12), OS_KEY_RIGHT);
}

/* A release means what its press meant, whatever happened to the modifiers in between. */
static void releases(void)
{
    keymap_t m = {0};
    event(&m, 2, 1, true, 0);
    event(&m, 1, 1, true, 0);
    CHECK_EQ(last.code, 'Q');
    event(&m, 2, 1, false, 0);
    CHECK(event(&m, 1, 1, false, 0));
    CHECK_EQ(last.code, 'Q');
    /* A release without a press is dropped. */
    CHECK(!event(&m, 1, 2, false, 0));
}

static void repeats(void)
{
    keymap_t m = {0};
    os_key_t r;
    CHECK_EQ(keymap_next(&m), INT64_MAX);
    event(&m, 3, 12, true, 1000);
    CHECK_EQ(keymap_next(&m), 351000);
    CHECK(!keymap_repeat(&m, 350999, &r));
    CHECK(keymap_repeat(&m, 351000, &r));
    CHECK_EQ(r.code, OS_KEY_RIGHT);
    CHECK_EQ(r.kind, OS_REPEAT);
    CHECK(!keymap_repeat(&m, 351000, &r));
    CHECK_EQ(keymap_next(&m), 441000);
    CHECK(keymap_repeat(&m, 441500, &r));
    CHECK_EQ(keymap_next(&m), 531000);

    /* Late by seconds: one repeat, then the rhythm starts again from now. */
    CHECK(keymap_repeat(&m, 5000000, &r));
    CHECK(!keymap_repeat(&m, 5000000, &r));
    CHECK_EQ(keymap_next(&m), 5090000);

    /* A modifier does not stop it, a second key takes over, and its release ends it. */
    event(&m, 2, 1, true, 5000000);
    CHECK_EQ(keymap_next(&m), 5090000);
    event(&m, 1, 1, true, 5050000);
    CHECK_EQ(keymap_next(&m), 5400000);
    CHECK(keymap_repeat(&m, 5400000, &r));
    CHECK_EQ(r.code, 'Q');
    event(&m, 3, 12, false, 5410000);
    CHECK_EQ(keymap_next(&m), 5490000);
    event(&m, 1, 1, false, 5420000);
    CHECK_EQ(keymap_next(&m), INT64_MAX);
}

/* Fn with - and = keeps the characters and says that Fn is down: the volume over an app. */
static void volume(void)
{
    keymap_t m = {0};
    event(&m, 2, 0, true, 0); /* Fn */
    CHECK_EQ(tap(&m, 0, 11), '-');
    CHECK_EQ(last.held, OS_FN);
    CHECK_EQ(tap(&m, 0, 12), '=');
    CHECK_EQ(last.held, OS_FN);
}

/* What each key of a row types, one after the other. */
static void types(keymap_t *m, int row, int from, const uint16_t *want)
{
    for (int i = 0; want[i]; i++)
        CHECK_EQ(tap(m, row, from + i), want[i]);
}

/* The standard Russian layout by the places of the keys. */
static void cyrillic(void)
{
    keymap_t m = {.typing = true, .second = true, .cyrillic = true};
    types(&m, 0, 1, u"1234567890-=");
    types(&m, 1, 1, u"йцукенгшщзхъ\\");
    types(&m, 2, 2, u"фывапролджэ");
    types(&m, 3, 3, u"ячсмитьбю. ");
    CHECK_EQ(tap(&m, 0, 0), OS_KEY_ESC);
    CHECK_EQ(tap(&m, 0, 13), OS_KEY_BACKSPACE);
    CHECK_EQ(tap(&m, 1, 0), OS_KEY_TAB);
    CHECK_EQ(tap(&m, 2, 13), OS_KEY_ENTER);
    event(&m, 2, 1, true, 0); /* Shift */
    types(&m, 0, 1, u"!\"№;%:?*()_+");
    types(&m, 1, 1, u"ЙЦУКЕНГШЩЗХЪ/");
    types(&m, 2, 2, u"ФЫВАПРОЛДЖЭ");
    types(&m, 3, 3, u"ЯЧСМИТЬБЮ, ");
    m.caps = true;
    types(&m, 1, 1, u"йцукенгшщзхъ/");
    CHECK_EQ(tap(&m, 0, 3), u'№'); /* Caps only changes letters. */
    event(&m, 2, 1, false, 0);
    types(&m, 2, 2, u"ФЫВАПРОЛДЖЭ");
    types(&m, 0, 1, u"1234567890-=");

    /* With Fn the arrows and ё. */
    m.caps = false;
    event(&m, 2, 0, true, 0);
    CHECK_EQ(tap(&m, 0, 0), u'ё');
    CHECK_EQ(tap(&m, 2, 11), OS_KEY_UP);
    CHECK_EQ(tap(&m, 3, 10), OS_KEY_LEFT);
    CHECK_EQ(tap(&m, 3, 11), OS_KEY_DOWN);
    CHECK_EQ(tap(&m, 3, 12), OS_KEY_RIGHT);
    CHECK_EQ(last.held, OS_FN);
    CHECK_EQ(tap(&m, 0, 13), OS_KEY_DELETE);
    CHECK_EQ(tap(&m, 3, 9), 'm'); /* Fn and M mute. */
    CHECK_EQ(last.held, OS_FN);
    m.caps = true;
    CHECK_EQ(tap(&m, 0, 0), u'Ё');
    event(&m, 2, 1, true, 0);
    CHECK_EQ(tap(&m, 0, 0), u'ё');
    m.caps = false;
    CHECK_EQ(tap(&m, 0, 0), u'Ё');
    event(&m, 2, 1, false, 0);
    event(&m, 2, 0, false, 0);

    /* Outside a text field the arrows need no Fn, and the other keys are letters. */
    m.typing = false;
    CHECK_EQ(tap(&m, 2, 11), OS_KEY_UP);
    CHECK_EQ(tap(&m, 3, 12), OS_KEY_RIGHT);
    CHECK_EQ(tap(&m, 2, 12), u'э');
}

/* A sign that both layouts have on different keys tells which one it is from, from its press to its
 * release. */
static void marks(void)
{
    keymap_t m = {.typing = true, .second = true, .cyrillic = true};
    static const struct {
        int row, column;
        bool shift;
        unsigned code, held;
    } keys[] = {{3, 12, false, '.', OS_CYRILLIC}, {3, 12, true, ',', OS_SHIFT | OS_CYRILLIC},
                {0, 7, true, '?', OS_SHIFT | OS_CYRILLIC}, {1, 13, true, '/', OS_SHIFT | OS_CYRILLIC},
                {2, 11, false, u'ж', OS_CYRILLIC}, {0, 3, true, u'№', OS_SHIFT | OS_CYRILLIC},
                {0, 3, false, '3', 0}, {0, 8, true, '*', OS_SHIFT}, {3, 13, false, ' ', 0},
                {2, 13, false, OS_KEY_ENTER, 0}, {0, 0, false, OS_KEY_ESC, 0}};
    for (unsigned i = 0; i < sizeof keys / sizeof *keys; i++) {
        if (keys[i].shift)
            event(&m, 2, 1, true, 0);
        CHECK(event(&m, keys[i].row, keys[i].column, true, 0));
        CHECK(last.code == keys[i].code && last.held == keys[i].held);
        m.cyrillic = false; /* It was switched while the key was down. */
        CHECK(keymap_repeat(&m, 350000, &last));
        CHECK(last.code == keys[i].code && last.held == keys[i].held);
        CHECK(event(&m, keys[i].row, keys[i].column, false, 360000));
        CHECK(last.code == keys[i].code && last.held == keys[i].held);
        m.cyrillic = true;
        if (keys[i].shift)
            event(&m, 2, 1, false, 0);
    }
    event(&m, 2, 0, true, 0);
    CHECK_EQ(tap(&m, 0, 0), u'ё');
    CHECK_EQ(last.held, OS_FN | OS_CYRILLIC);
    event(&m, 2, 0, false, 0);
    m.cyrillic = false;
    CHECK_EQ(tap(&m, 3, 11), '.');
    CHECK_EQ(last.held, 0);
    CHECK_EQ(tap(&m, 0, 0), OS_KEY_ESC); /* No mark stays on a key. */
    CHECK_EQ(last.held, 0);
}

/* Ctrl, Opt and Alt with a key mean the same in both layouts. */
static void shortcuts(void)
{
    static const int columns[] = {0, 1, 2};
    for (int typing = 0; typing < 2; typing++)
        for (unsigned i = 0; i < 3; i++)
            for (int shift = 0; shift < 2; shift++)
                for (int k = 0; k < KEY_COUNT; k++) {
                    if ((k >= 28 && k <= 29) || (k >= 42 && k <= 44))
                        continue;
                    keymap_t latin = {.typing = typing}, m = {.typing = typing, .second = true, .cyrillic = true};
                    event(&latin, 3, columns[i], true, 0);
                    event(&m, 3, columns[i], true, 0);
                    if (shift) {
                        event(&latin, 2, 1, true, 0);
                        event(&m, 2, 1, true, 0);
                    }
                    CHECK_EQ(tap(&m, k / 14, k % 14), tap(&latin, k / 14, k % 14));
                    CHECK(m.cyrillic);
                }
    keymap_t m = {.typing = true, .second = true, .cyrillic = true};
    event(&m, 3, 0, true, 0);
    CHECK_EQ(tap(&m, 3, 5), 'c');
    CHECK_EQ(last.held, OS_CTRL);
}

/* Alt and Shift, in either order and without another key. */
static void chord(void)
{
    enum { FN, SHIFT, ALT, KEYS };
    static const int at[KEYS][2] = {{2, 0}, {2, 1}, {3, 2}};
#define HOLD(k, down) CHECK(!event(&m, at[k][0], at[k][1], down, 0))
    keymap_t m = {.typing = true, .second = true};
    for (int order = 0; order < 4; order++) {
        HOLD(order & 1 ? ALT : SHIFT, true);
        HOLD(order & 1 ? SHIFT : ALT, true);
        CHECK_EQ(m.cyrillic, order & 1);
        HOLD(order & 2 ? ALT : SHIFT, false);
        CHECK_EQ(m.cyrillic, !(order & 1));
        HOLD(order & 2 ? SHIFT : ALT, false);
        CHECK_EQ(m.cyrillic, !(order & 1)); /* Once. */
        CHECK(!m.caps && !m.held);
    }
    CHECK(!m.cyrillic);

    /* A key in between: that was Ą. */
    HOLD(ALT, true);
    HOLD(SHIFT, true);
    CHECK_EQ(tap(&m, 2, 2), 0x104);
    HOLD(SHIFT, false);
    HOLD(ALT, false);
    CHECK(!m.cyrillic);

    /* Three of them are neither chord, whichever came last. */
    for (int last_key = 0; last_key < KEYS; last_key++) {
        HOLD((last_key + 1) % KEYS, true);
        HOLD((last_key + 2) % KEYS, true);
        HOLD(last_key, true);
        for (int i = 0; i < KEYS; i++)
            HOLD(i, false);
        CHECK(!m.cyrillic && !m.caps);
    }

    /* Fn and Shift stay with Caps, also in Cyrillic. */
    m.cyrillic = true;
    HOLD(FN, true);
    HOLD(SHIFT, true);
    HOLD(FN, false);
    HOLD(SHIFT, false);
    CHECK(m.caps && m.cyrillic);
    CHECK_EQ(tap(&m, 1, 1), u'Й');

    /* The release and the repeats have the code of the press, in whichever layout it was. */
    m.caps = false;
    event(&m, 1, 1, true, 0);
    CHECK_EQ(last.code, u'й');
    HOLD(ALT, true);
    HOLD(SHIFT, true);
    HOLD(SHIFT, false);
    HOLD(ALT, false);
    CHECK(!m.cyrillic);
    CHECK(keymap_repeat(&m, 350000, &last));
    CHECK_EQ(last.code, u'й');
    CHECK(event(&m, 1, 1, false, 360000));
    CHECK_EQ(last.code, u'й');
    CHECK_EQ(tap(&m, 1, 1), 'q');

    /* Without a second layout the keys do nothing. */
    m = (keymap_t){.typing = true};
    HOLD(ALT, true);
    HOLD(SHIFT, true);
    HOLD(ALT, false);
    HOLD(SHIFT, false);
    CHECK(!m.cyrillic && !m.caps);
#undef HOLD
}

/* In UTF-8, for a text field. */
static void utf8(void)
{
    char out[3];
    CHECK_EQ(os_key_text(&(os_key_t){u'ы', 0, OS_PRESS}, out), 2);
    CHECK(!memcmp(out, "ы", 2));
    CHECK_EQ(os_key_text(&(os_key_t){u'Ё', OS_FN | OS_SHIFT, OS_REPEAT}, out), 2);
    CHECK(!memcmp(out, "Ё", 2));
    CHECK_EQ(os_key_text(&(os_key_t){u'№', OS_SHIFT, OS_PRESS}, out), 3);
    CHECK(!memcmp(out, "№", 3));
}

int main(void)
{
    cyrillic();
    marks();
    shortcuts();
    chord();
    utf8();
    legends();
    volume();
    modifiers();
    accents();
    typing();
    releases();
    repeats();
    TEST_END();
}
