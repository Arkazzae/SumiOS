#include "system/keymap.h"
#include "test.h"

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


/* Russian ЙЦУКЕН on the same keys, Fn + Space switches, Fn + top-left gives ё. */
static void russian(void)
{
    keymap_t m = {.typing = true};
    keymap_set_layout(&m, KEYMAP_RU);
    CHECK_EQ(tap(&m, 1, 1), 0x439); /* й */
    CHECK_EQ(tap(&m, 1, 9), 0x449); /* щ */
    CHECK_EQ(tap(&m, 2, 2), 0x444); /* ф */
    CHECK_EQ(tap(&m, 3, 3), 0x44f); /* я */
    CHECK_EQ(tap(&m, 3, 10), 0x431); /* б */
    CHECK_EQ(tap(&m, 3, 11), 0x44e); /* ю */
    CHECK_EQ(tap(&m, 3, 12), '.');   /* . */
    CHECK_EQ(tap(&m, 0, 0), OS_KEY_ESC);
    event(&m, 2, 1, true, 0);
    CHECK_EQ(tap(&m, 1, 1), 0x419); /* Й */
    event(&m, 2, 1, false, 0);
    event(&m, 2, 0, true, 0);
    CHECK_EQ(tap(&m, 0, 0), 0x451); /* ё */
    event(&m, 2, 1, true, 0);
    CHECK_EQ(tap(&m, 0, 0), 0x401); /* Ё */
    event(&m, 2, 1, false, 0);
    event(&m, 2, 0, false, 0);
    event(&m, 2, 0, true, 0);
    CHECK(!event(&m, 3, 13, true, 0)); /* Fn + Space: no character */
    CHECK_EQ(m.layout, KEYMAP_US);
    CHECK(!event(&m, 3, 13, false, 0));
    event(&m, 2, 0, false, 0);
    CHECK_EQ(tap(&m, 1, 1), 'q');
    event(&m, 2, 0, true, 0);
    CHECK(!event(&m, 3, 13, true, 0));
    CHECK_EQ(m.layout, KEYMAP_RU);
    event(&m, 3, 13, false, 0);
    event(&m, 2, 0, false, 0);
    event(&m, 2, 1, true, 0);
    CHECK_EQ(tap(&m, 1, 1), 0x419);
    event(&m, 2, 1, false, 0);
    m.caps = true;
    CHECK_EQ(tap(&m, 1, 1), 0x419); /* Caps on Й */
    m.caps = false;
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

int main(void)
{
    legends();
    volume();
    modifiers();
    accents();
    typing();
    releases();
    repeats();
    russian();
    TEST_END();
}
