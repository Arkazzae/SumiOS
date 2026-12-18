#include "system/awake.h"
#include "test.h"

#define S 1000000LL

static int64_t next;

static awake_state_t at(awake_t *a, int64_t now, int64_t off, int64_t held, bool game)
{
    return awake_at(a, now, &(awake_facts_t){off, held, game}, &next);
}

static bool key(awake_t *a, uint16_t code, os_key_kind_t kind, int64_t now)
{
    return awake_key(a, (os_key_t){code, 0, kind}, now);
}

/* The four times of the settings, for an app and a game, from a key at 5 s. */
static void settings(void)
{
    static const int64_t offs[] = {30 * S, 60 * S, 120 * S, 300 * S};
    for (int i = 0; i < 4; i++) {
        for (int game = 0; game < 2; game++) {
            int64_t off = offs[i], dim = (off - 10 * S) << game, dark = off << game;
            awake_t a = {0};
            CHECK(awake_key(&a, (os_key_t){'a', 0, OS_PRESS}, 5 * S));
            CHECK_EQ(at(&a, 5 * S + dim - 1, off, 0, game), AWAKE_LIT);
            CHECK_EQ(next, 5 * S + dim);
            CHECK_EQ(at(&a, 5 * S + dim, off, 0, game), AWAKE_DIMMED);
            CHECK_EQ(next, 5 * S + dark);
            CHECK_EQ(at(&a, 5 * S + dark - 1, off, 0, game), AWAKE_DIMMED);
            CHECK_EQ(at(&a, 5 * S + dark, off, 0, game), AWAKE_DARK);
            CHECK_EQ(next, INT64_MAX);
            CHECK_EQ(at(&a, 5 * S + 10 * dark, off, 0, game), AWAKE_DARK);
        }
    }
    /* 30 s: dims at 20 s, dark at 30 s, and for a game at 40 s and 60 s. */
    awake_t a = {0};
    CHECK_EQ(at(&a, 0, 30 * S, 0, false), AWAKE_LIT);
    CHECK_EQ(next, 20 * S);
    CHECK_EQ(at(&a, 0, 30 * S, 0, true), AWAKE_LIT);
    CHECK_EQ(next, 40 * S);
    CHECK_EQ(at(&a, 40 * S, 30 * S, 0, true), AWAKE_DIMMED);
    CHECK_EQ(next, 60 * S);
}

static void never(void)
{
    for (int game = 0; game < 2; game++) {
        awake_t a = {0};
        CHECK_EQ(at(&a, INT64_MAX / 2, INT64_MAX, 0, game), AWAKE_LIT);
        CHECK_EQ(next, INT64_MAX);
        CHECK_EQ(at(&a, INT64_MAX - 1, INT64_MAX, 0, game), AWAKE_LIT);
        CHECK_EQ(at(&a, INT64_MAX - 1, INT64_MAX, INT64_MAX, game), AWAKE_LIT);
        CHECK_EQ(next, INT64_MAX);
    }
}

/* A shorter time chosen while the screen is on takes effect at once. */
static void shorter(void)
{
    awake_t a = {0};
    CHECK_EQ(at(&a, 115 * S, 300 * S, 0, false), AWAKE_LIT);
    CHECK_EQ(at(&a, 115 * S, 120 * S, 0, false), AWAKE_DIMMED);
    CHECK_EQ(at(&a, 115 * S, 30 * S, 0, false), AWAKE_DARK);
}

/* An app that plays keeps the screen on, and the time counts from when it stops. */
static void playing(void)
{
    awake_t a = {0};
    CHECK_EQ(at(&a, 25 * S, 30 * S, INT64_MAX, false), AWAKE_LIT);
    CHECK_EQ(next, INT64_MAX);
    CHECK_EQ(at(&a, 300 * S, 30 * S, INT64_MAX, false), AWAKE_LIT);
    CHECK_EQ(next, INT64_MAX);
    CHECK_EQ(at(&a, 301 * S, 30 * S, 0, false), AWAKE_LIT);
    CHECK_EQ(next, 320 * S);
    CHECK_EQ(at(&a, 320 * S, 30 * S, 0, false), AWAKE_DIMMED);
    CHECK_EQ(at(&a, 330 * S, 30 * S, 0, false), AWAKE_DARK);

    /* It lights a dimmed screen again, and leaves a dark one dark. */
    a = (awake_t){0};
    CHECK_EQ(at(&a, 25 * S, 30 * S, 0, false), AWAKE_DIMMED);
    CHECK_EQ(at(&a, 26 * S, 30 * S, INT64_MAX, false), AWAKE_LIT);
    a = (awake_t){0};
    CHECK_EQ(at(&a, 30 * S, 30 * S, 0, false), AWAKE_DARK);
    CHECK_EQ(at(&a, 31 * S, 30 * S, INT64_MAX, false), AWAKE_DARK);
    CHECK_EQ(next, INT64_MAX);
    CHECK_EQ(at(&a, 400 * S, 30 * S, 0, false), AWAKE_DARK);
}

/* A card that counts keeps the screen on until its end, and the time counts from there. */
static void counting(void)
{
    awake_t a = {0};
    CHECK_EQ(at(&a, 10 * S, 30 * S, 50 * S, false), AWAKE_LIT);
    CHECK_EQ(next, 50 * S);
    CHECK_EQ(at(&a, 45 * S, 30 * S, 50 * S, false), AWAKE_LIT);
    CHECK_EQ(next, 50 * S);
    /* Asked late, while the card is still there. */
    CHECK_EQ(at(&a, 69 * S, 30 * S, 50 * S, false), AWAKE_LIT);
    CHECK_EQ(next, 70 * S);
    CHECK_EQ(at(&a, 70 * S, 30 * S, 0, false), AWAKE_DIMMED);
    CHECK_EQ(at(&a, 80 * S, 30 * S, 0, false), AWAKE_DARK);

    /* A game doubles the time after it as well. */
    a = (awake_t){0};
    CHECK_EQ(at(&a, 50 * S, 30 * S, 50 * S, true), AWAKE_LIT);
    CHECK_EQ(next, 90 * S);

    /* A card that ended before the last key changes nothing. */
    a = (awake_t){0};
    CHECK(key(&a, 'a', OS_PRESS, 60 * S));
    CHECK_EQ(at(&a, 61 * S, 30 * S, 50 * S, false), AWAKE_LIT);
    CHECK_EQ(next, 80 * S);
}

static void dimmed(void)
{
    awake_t a = {0};
    CHECK_EQ(at(&a, 20 * S, 30 * S, 0, false), AWAKE_DIMMED);
    CHECK(key(&a, 'a', OS_PRESS, 21 * S));
    CHECK_EQ(a.state, AWAKE_LIT);
    CHECK(key(&a, 'a', OS_REPEAT, 22 * S));
    CHECK(key(&a, 'a', OS_RELEASE, 23 * S));
    CHECK_EQ(at(&a, 23 * S, 30 * S, 0, false), AWAKE_LIT);
    CHECK_EQ(next, 43 * S);

    /* G0 brings the level back without saying that it woke the screen. */
    CHECK_EQ(at(&a, 43 * S, 30 * S, 0, false), AWAKE_DIMMED);
    CHECK(!awake_touch(&a, 44 * S));
    CHECK_EQ(a.state, AWAKE_LIT);
    CHECK_EQ(a.since, 44 * S);
}

/* The whole stroke of the key that lights the screen is dropped, and nothing else. */
static void waking(void)
{
    awake_t a = {0};
    CHECK_EQ(at(&a, 30 * S, 30 * S, 0, false), AWAKE_DARK);
    CHECK(!key(&a, 'a', OS_PRESS, 31 * S));
    CHECK_EQ(a.state, AWAKE_LIT);
    CHECK(!key(&a, 'a', OS_REPEAT, 31 * S + 350000));
    CHECK(!key(&a, 'a', OS_REPEAT, 31 * S + 440000));
    /* A second key while the first is held. */
    CHECK(key(&a, 'b', OS_PRESS, 32 * S));
    CHECK(key(&a, 'b', OS_REPEAT, 33 * S));
    CHECK(key(&a, 'b', OS_RELEASE, 34 * S));
    CHECK(!key(&a, 'a', OS_REPEAT, 34 * S));
    CHECK(!key(&a, 'a', OS_RELEASE, 35 * S));
    CHECK_EQ(a.waking, 0);
    /* The next stroke of the same key goes on. */
    CHECK(key(&a, 'a', OS_PRESS, 36 * S));
    CHECK(key(&a, 'a', OS_RELEASE, 36 * S));
    /* Its repeats keep the screen on while it is held. */
    CHECK_EQ(at(&a, 66 * S, 30 * S, 0, false), AWAKE_DARK);
    CHECK(!key(&a, OS_KEY_ESC, OS_PRESS, 90 * S));
    CHECK(!key(&a, OS_KEY_ESC, OS_REPEAT, 115 * S));
    CHECK_EQ(at(&a, 115 * S, 30 * S, 0, false), AWAKE_LIT);
    CHECK(!key(&a, OS_KEY_ESC, OS_RELEASE, 116 * S));

    /* The release of a key held from before only wakes the screen. */
    CHECK_EQ(at(&a, 146 * S, 30 * S, 0, false), AWAKE_DARK);
    CHECK(!key(&a, 'c', OS_RELEASE, 150 * S));
    CHECK_EQ(a.waking, 0);
    CHECK(key(&a, 'c', OS_PRESS, 151 * S));

    /* A repeat that wakes it drops the rest of its stroke too. */
    CHECK_EQ(at(&a, 181 * S, 30 * S, 0, false), AWAKE_DARK);
    CHECK(!key(&a, 'c', OS_REPEAT, 182 * S));
    CHECK(!key(&a, 'c', OS_RELEASE, 183 * S));

    /* A release that never came does not swallow the next press. */
    CHECK_EQ(at(&a, 213 * S, 30 * S, 0, false), AWAKE_DARK);
    CHECK(!key(&a, 'd', OS_PRESS, 214 * S));
    CHECK(key(&a, 'd', OS_PRESS, 215 * S));
    CHECK(key(&a, 'd', OS_REPEAT, 216 * S));
    CHECK(key(&a, 'd', OS_RELEASE, 217 * S));
}

static void touch(void)
{
    awake_t a = {0};
    CHECK_EQ(at(&a, 30 * S, 30 * S, 0, false), AWAKE_DARK);
    CHECK(awake_touch(&a, 40 * S));
    CHECK(!awake_touch(&a, 41 * S));
    CHECK_EQ(at(&a, 41 * S, 30 * S, 0, false), AWAKE_LIT);
    CHECK_EQ(next, 61 * S);
    /* G0 lights it, and a key afterwards goes on. */
    CHECK_EQ(at(&a, 71 * S, 30 * S, 0, false), AWAKE_DARK);
    CHECK(awake_touch(&a, 72 * S));
    CHECK(key(&a, 'a', OS_PRESS, 73 * S));
}

/* A game whose screen went dark for 60 s, seen 10 s late, then woken by a key. */
static void dark_time(void)
{
    awake_t a = {0};
    CHECK(key(&a, 'a', OS_PRESS, 1 * S));
    CHECK_EQ(at(&a, 50 * S, 30 * S, 0, true), AWAKE_DIMMED);
    CHECK_EQ(awake_dark_us(&a, 50 * S), 0);
    CHECK_EQ(at(&a, 71 * S, 30 * S, 0, true), AWAKE_DARK);
    CHECK_EQ(awake_dark_us(&a, 71 * S), 10 * S);
    CHECK_EQ(at(&a, 100 * S, 30 * S, 0, true), AWAKE_DARK);
    CHECK_EQ(awake_dark_us(&a, 100 * S), 39 * S);
    CHECK(!key(&a, 'b', OS_PRESS, 121 * S));
    CHECK_EQ(awake_dark_us(&a, 121 * S), 60 * S);
    CHECK_EQ(awake_dark_us(&a, 500 * S), 60 * S);
    /* Dimmed again, and dark a second time for 5 s. */
    CHECK_EQ(at(&a, 182 * S, 30 * S, 0, true), AWAKE_DARK);
    CHECK(awake_touch(&a, 186 * S));
    CHECK_EQ(awake_dark_us(&a, 200 * S), 65 * S);
}

static void levels(void)
{
    /* The ten steps of the settings, as shell_backlight gives them. */
    for (int b = 1; b <= 10; b++) {
        uint8_t full = (uint8_t)((b * 255 + 5) / 10);
        CHECK_EQ(awake_level(AWAKE_LIT, full), full);
        CHECK_EQ(awake_level(AWAKE_DIMMED, full), full / 4);
        CHECK_EQ(awake_level(AWAKE_DARK, full), 0);
    }
    for (int full = 1; full < 8; full++)
        CHECK_EQ(awake_level(AWAKE_DIMMED, (uint8_t)full), full < 4 ? 1 : full / 4);
    CHECK_EQ(awake_level(AWAKE_DIMMED, 26), 6);
    CHECK_EQ(awake_level(AWAKE_DIMMED, 255), 63);
}

int main(void)
{
    settings();
    never();
    shorter();
    playing();
    counting();
    dimmed();
    waking();
    touch();
    dark_time();
    levels();
    TEST_END();
}
