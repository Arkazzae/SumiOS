/* The PIN on the device's own store over a model of its flash, with the key
 * derivation in software, and its pictures against approved ones. The desktop
 * around it is in lock_preview.h. */
#include "../lock.h"
#include "../lock_view.h"
#include "../app.h"
#include "../civil.h"
#include "../home.h"
#include "../keys.h"
#include "../preferences.h"
#include "../store.h"
#include "../vault.h"
#include "../../../tests/test.h"
#include "common/picture.h"
#include "gfx/color.h"
#include "nor.h"
#include "shell/shell.h"
#include <string.h>

enum { SECOND = 1000000 };
extern bool no_sha;
static int64_t now;
static bool no_random;
static uint8_t salt_from;

bool vault_random(uint8_t *out, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        out[i] = (uint8_t)(salt_from + i);
    return !no_random;
}

/* The home screen behind it, and a card. */
static shell_t shell;
static bool open_app;
static s3_notice_t notice;
static const char *owner = "timer";
const char *s3_app_id(void) { return open_app ? "notes" : ""; }
bool s3_app_sushi(void) { return false; }
const char *s3_app_name(void) { return "Notes"; }
const char *s3_home_name(const char *id) { return !strcmp(id, "timer") ? s3_text(TEXT_TIMER) : id; }
void s3_home_quiet(gfx_surface_t *s, int64_t at) { shell_locked(&shell, s, at); }
const char *s3_home_hour(char out[9], int64_t at) { return shell_clock(&shell, out, at); }
const s3_notice_t *s3_notice_at(unsigned i) { static const s3_notice_t none; return i ? &none : &notice; }
const char *s3_notice_owner(unsigned i) { return i ? "" : owner; }
int64_t s3_wall_utc(void) { return INT64_C(1781256060000000) + now; }

/* ---- Keys and turns ---- */

static int key(int code, os_key_kind_t kind)
{
    return s3_lock_key(&(os_key_t){.code = (uint16_t)code, .kind = kind}, now);
}

static void press(int code)
{
    CHECK(key(code, OS_PRESS) != S3_LOCK_PASS);
    CHECK_EQ(key(code, OS_RELEASE), S3_LOCK_KEPT);
}

static void type(const char *digits)
{
    while (*digits)
        press(*digits++);
}

static unsigned turns(void)
{
    unsigned n = 0;
    while (s3_lock_working()) {
        ++n;
        s3_lock_step(now);
    }
    return n;
}

static void enter(const char *digits)
{
    type(digits);
    press(S3_KEY_ENTER);
    turns();
}

static s3_lock_view_t view(void)
{
    return s3_lock_view(now);
}

/* A start with what is in flash, and nothing of before. */
static void restart(void)
{
    static _Alignas(4) uint8_t scratch[S3_STORE_SCRATCH];
    reset_io();
    CHECK(s3_store_mount(scratch, sizeof scratch));
    now = 0;
    s3_lock_restore(now);
}

static void fresh(void)
{
    memset(disk, 0xff, sizeof disk);
    no_random = no_sha = false;
    salt_from = 7;
    restart();
}

static void make(const char *digits)
{
    s3_lock_ask(S3_LOCK_NEW, now);
    enter(digits);
    enter(digits);
}

static uint8_t *record(void)
{
    static uint8_t r[S3_LOCK_BYTES + 8];
    memset(r, 0, sizeof r);
    return s3_app_load(S3_SYSTEM_ID, S3_LOCK_KEY, r, sizeof r) == S3_LOCK_BYTES ? r : NULL;
}

static unsigned count(void)
{
    uint8_t *r = record();
    return r ? r[2] : 999;
}

/* ---- What must hold ---- */

static void nothing_without_a_pin(void)
{
    fresh();
    CHECK(!s3_lock_set() && !s3_locked() && !s3_lock_now(now));
    CHECK(!s3_lock_tick(now, INT64_C(900) * SECOND, false) && !s3_locked());
    CHECK_EQ(key('5', OS_PRESS), S3_LOCK_PASS);
    CHECK_EQ(key('5', OS_REPEAT), S3_LOCK_PASS);
    CHECK_EQ(key('5', OS_RELEASE), S3_LOCK_PASS);
    s3_lock_later();
    CHECK(!s3_lock_tick(now, -1, false) && !s3_locked());
}

static void setting(void)
{
    fresh();
    s3_lock_ask(S3_LOCK_CHANGE, now); /* There is nothing to change. */
    CHECK_EQ(view().shows, S3_LOCK_AWAY);
    s3_lock_ask(S3_LOCK_NEW, now);
    CHECK(view().shows == S3_LOCK_PIN && view().wants == S3_LOCK_FIRST && !s3_locked());
    enter("123"); /* Too short: Enter does nothing. */
    CHECK(view().wants == S3_LOCK_FIRST && view().typed == 3);
    enter("45678999");
    CHECK(view().wants == S3_LOCK_AGAIN && view().typed == 0); /* Eight of them. */
    enter("12345679");
    CHECK(view().wants == S3_LOCK_FIRST && view().says == S3_LOCK_SAYS_DIFFER && !record());
    enter("1234");
    enter("12340"); /* The same beginning is not the same. */
    CHECK(view().says == S3_LOCK_SAYS_DIFFER && !record());
    enter("1234");
    type("1235");
    press(S3_KEY_BACKSPACE);
    type("4");
    press(S3_KEY_ENTER);
    CHECK(s3_lock_working() && !s3_lock_set());
    CHECK_EQ(key('9', OS_PRESS), S3_LOCK_KEPT); /* No key counts meanwhile. */
    CHECK_EQ(turns(), (S3_LOCK_ROUNDS - 1 + VAULT_TURN - 1) / VAULT_TURN);
    CHECK(s3_lock_set() && !s3_locked() && view().shows == S3_LOCK_AWAY);
    /* It is in flash, whole, and says nothing of the PIN in clear. */
    uint8_t *r = record();
    CHECK(r && r[0] == 1 && r[1] == S3_LOCK_DARK && !r[2] && !r[3]);
    CHECK_EQ(r[4] | r[5] << 8 | r[6] << 16, S3_LOCK_ROUNDS);
    /* hashlib.pbkdf2_hmac("sha256", b"1234", bytes(range(7, 23)), 1000) */
    static const uint8_t want[] = {0xc1,0xb1,0xc7,0x15,0xc2,0x3a,0xae,0x4e,0x2b,0xe6,0xa6,0xad,0xfa,0xd9,0xda,0x52,0x75,0xb2,0x41,0xa6,0x79,0x29,0xd0,0x00,0xad,0xc3,0x37,0xce,0x1b,0x1c,0xf7,0x51};
    CHECK(!memcmp(r + 24, want, sizeof want));
    CHECK(s3_storage() == S3_FLASH);
    restart();
    CHECK(s3_lock_set() && s3_locked() && view().shows == S3_LOCK_CLOCK);
    enter("1234");
    CHECK(!s3_locked());
    /* Esc leaves without a change. */
    s3_lock_ask(S3_LOCK_CHANGE, now);
    press(S3_KEY_ESC);
    CHECK(view().shows == S3_LOCK_AWAY && s3_lock_set() && !s3_locked());
}

static void changing(void)
{
    fresh();
    make("1234");
    CHECK(s3_lock_choose(S3_LOCK_FIVE) && !s3_lock_choose(S3_LOCK_WHENS));
    salt_from = 90;
    s3_lock_ask(S3_LOCK_CHANGE, now);
    enter("4321");
    CHECK(view().says == S3_LOCK_SAYS_WRONG && view().wants == S3_LOCK_PRESENT && count() == 1);
    enter("1234");
    CHECK(view().wants == S3_LOCK_FIRST && !count());
    press(S3_KEY_ESC); /* The old one stays. */
    s3_lock_now(now);
    enter("1234");
    CHECK(!s3_locked());
    s3_lock_ask(S3_LOCK_CHANGE, now);
    enter("1234");
    enter("87654321");
    enter("87654321");
    CHECK(view().shows == S3_LOCK_AWAY && record()[8] == 90 && s3_lock_when() == S3_LOCK_FIVE);
    restart();
    CHECK(s3_lock_when() == S3_LOCK_FIVE);
    enter("1234");
    CHECK(s3_locked());
    enter("87654321");
    CHECK(!s3_locked());
    /* None again. */
    s3_lock_ask(S3_LOCK_REMOVE, now);
    enter("1111");
    CHECK(s3_lock_set() && record());
    enter("87654321");
    CHECK(!s3_lock_set() && !record() && view().shows == S3_LOCK_AWAY);
    restart();
    CHECK(!s3_lock_set() && !s3_locked());
}

/* Every count up to the longest wait: what it says, and that no try is taken a
 * moment early. */
static void tries(void)
{
    static const uint16_t waits[] = {0, 0, 0, 0, 30, 60, 120, 300, 900, 900, 900};
    fresh();
    make("1234");
    s3_lock_now(now);
    for (unsigned i = 0; i < sizeof waits / sizeof *waits; ++i) {
        enter("0000");
        s3_lock_view_t v = view();
        CHECK(s3_locked() && v.says == S3_LOCK_SAYS_WRONG && !v.typed);
        CHECK_EQ(count(), i + 1);
        CHECK_EQ(v.wait, waits[i]);
        CHECK_EQ(v.offers, i >= 4);
        if (i < 4)
            CHECK_EQ(v.left, 4 - i);
        if (!waits[i])
            continue;
        now += (int64_t)waits[i] * SECOND - 1;
        CHECK_EQ(view().wait, 1);
        CHECK_EQ(view().next, now + 1);
        /* Not even the right one, and it is not counted either. */
        CHECK(view().shows == S3_LOCK_PIN);
        enter("1234");
        CHECK(s3_locked() && !view().typed && count() == i + 1);
        now += 1;
        CHECK(!view().wait);
    }
    enter("1234");
    CHECK(!s3_locked() && !count());
    /* And from the beginning. */
    s3_lock_now(now);
    enter("0000");
    CHECK(view().left == 4 && !view().wait);
    /* The count has an end and does not go round. */
    uint8_t r[S3_LOCK_BYTES];
    memcpy(r, record(), sizeof r);
    r[2] = 255;
    CHECK(s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, r, sizeof r) && s3_store_flush());
    restart();
    CHECK(view().wait == 900);
    now = INT64_C(900) * SECOND;
    enter("0000");
    CHECK(count() == 255 && view().wait == 900);
}

/* A check that G0 or the dark screen breaks off costs its try and its wait. */
static void broken_off(void)
{
    fresh();
    make("1234");
    s3_lock_now(now);
    for (unsigned i = 0; i < 4; ++i)
        enter("0000");
    type("1234");
    press(S3_KEY_ENTER);
    s3_lock_step(now);
    s3_lock_now(now);
    CHECK(s3_locked() && !s3_lock_working() && count() == 5);
    press(S3_KEY_ENTER);
    CHECK_EQ(view().wait, 30);
    CHECK(!s3_lock_step(now) && s3_locked());
}

/* The wait begins again after a start, and no time in between shortens it. */
static void restarts(void)
{
    fresh();
    make("1234");
    s3_lock_now(now);
    for (unsigned i = 0; i < 5; ++i)
        enter("0000");
    now += INT64_C(29) * SECOND;
    restart();
    press(S3_KEY_ENTER);
    CHECK(s3_locked() && view().wait == 30 && view().offers);
    now += INT64_C(30) * SECOND;
    enter("1234");
    CHECK(!s3_locked());
}

/* The power goes at every moment of a wrong try. Nothing of the answer may show
 * before the count is in flash, so whoever saw one finds it counted. */
static void cut(void)
{
    static uint8_t before[S3_VOLUME];
    fresh();
    make("1234");
    memcpy(before, disk, sizeof disk);
    unsigned changes = 0;
    for (unsigned at = 1; !changes || at <= changes; ++at) {
        for (unsigned partial = 0; partial < 3; ++partial) {
            memcpy(disk, before, sizeof disk);
            restart();
            type("0000");
            reset_io();
            nor.fail_change = at;
            nor.partial = partial;
            press(S3_KEY_ENTER);
            if (!changes)
                changes = nor.programs + nor.erases + 8;
            bool answered = false;
            while (s3_lock_working())
                answered |= s3_lock_step(now);
            CHECK(answered && s3_locked());
            CHECK(view().says == S3_LOCK_SAYS_WRONG && view().left == 4);
        }
    }
    /* In flash as soon as the key is taken, long before the answer. */
    memcpy(disk, before, sizeof disk);
    restart();
    type("0000");
    press(S3_KEY_ENTER);
    CHECK(s3_lock_working() && s3_storage() == S3_FLASH);
    restart();
    CHECK_EQ(count(), 1);
    /* The right one counts as well until it is known to be right. */
    type("1234");
    press(S3_KEY_ENTER);
    restart();
    CHECK(count() == 2 && s3_locked());
    enter("1234");
    CHECK(!s3_locked() && s3_store_flush());
    restart();
    CHECK(count() == 0 && s3_locked());
}

/* Neither a damaged record nor one of a newer system opens the device or takes
 * a PIN. */
static void damaged(void)
{
    fresh();
    make("1234");
    uint8_t good[S3_LOCK_BYTES + 1] = {0};
    memcpy(good, record(), S3_LOCK_BYTES);
    static const struct { uint8_t at, value; } wrong[] = {
        {0, 0}, {0, 2}, {0, 255}, {1, S3_LOCK_WHENS}, {3, 1}, {5, 0}, {6, 255}, {7, 1},
    };
    enum { WRONG = sizeof wrong / sizeof *wrong };
    for (unsigned i = 0; i < WRONG + 3; ++i) {
        uint8_t r[S3_LOCK_BYTES + 1];
        memcpy(r, good, sizeof r);
        size_t size = i < WRONG ? S3_LOCK_BYTES : i == WRONG ? 1 : i == WRONG + 1 ? S3_LOCK_BYTES - 1 : S3_LOCK_BYTES + 1;
        if (i < WRONG)
            r[wrong[i].at] = wrong[i].value;
        CHECK(s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, r, size) && s3_store_flush());
        restart();
        CHECK(s3_lock_set() && s3_locked());
        press('1');
        CHECK(view().shows == S3_LOCK_PIN && view().broken && view().offers && !view().typed);
        enter("1234");
        CHECK(s3_locked() && !s3_lock_working());
        press(S3_KEY_TAB);
        press(S3_KEY_RIGHT);
        press(S3_KEY_ENTER);
        CHECK(!s3_lock_erases());
        press(S3_KEY_ENTER);
        CHECK(s3_lock_erases() && !s3_lock_erases());
    }
    CHECK(s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, good, S3_LOCK_BYTES) && s3_store_flush());
    restart();
    enter("1234");
    CHECK(!s3_locked());
}

/* Each bit of the hash matters, so a compare that stops early or looks at a
 * part would show here. */
static void compare(void)
{
    fresh();
    make("1234");
    uint8_t good[S3_LOCK_BYTES], r[S3_LOCK_BYTES];
    memcpy(good, record(), sizeof good);
    for (unsigned bit = 0; bit < 32 * 8; bit += 5) {
        memcpy(r, good, sizeof r);
        r[24 + bit / 8] ^= (uint8_t)(1 << bit % 8);
        CHECK(s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, r, sizeof r));
        s3_lock_restore(now);
        enter("1234");
        CHECK(s3_locked());
    }
    for (unsigned i = 0; i < 16; ++i) { /* And of the salt. */
        memcpy(r, good, sizeof r);
        r[8 + i] ^= 1;
        CHECK(s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, r, sizeof r));
        s3_lock_restore(now);
        enter("1234");
        CHECK(s3_locked());
    }
}

/* A store without room, a flash that fails, no random numbers, no engine: no PIN
 * is set, it says so, and what was there stays. */
static void refused(void)
{
    static uint8_t filler[1024];
    memset(filler, 1, sizeof filler);
    fresh();
    for (char name[] = "a"; s3_store_free() > 34; ++*name) {
        size_t n = s3_store_free() - 34;
        CHECK(s3_app_save("full", name, filler, n < sizeof filler ? n : sizeof filler));
    }
    CHECK(s3_store_free() < 34 + S3_LOCK_BYTES);
    make("1234");
    CHECK(!s3_lock_set() && !record() && view().says == S3_LOCK_SAYS_UNSAVED && view().wants == S3_LOCK_FIRST);
    restart();
    CHECK(!s3_locked());

    fresh();
    reset_io();
    nor.fail_change = 1;
    make("1234");
    CHECK(!s3_lock_set() && !record() && view().says == S3_LOCK_SAYS_UNSAVED);
    restart();
    CHECK(!s3_locked());

    fresh();
    no_random = true;
    make("1234");
    CHECK(!s3_lock_set() && !record() && view().says == S3_LOCK_SAYS_FAILED && !s3_lock_working());
    no_random = false;
    press(S3_KEY_ESC);
    no_sha = true;
    make("1234");
    CHECK(!s3_lock_set() && !record() && view().says == S3_LOCK_SAYS_FAILED);
    no_sha = false;
    press(S3_KEY_ESC);
    make("1234");
    CHECK(s3_lock_set());
    /* An engine that dies in front of the lock opens nothing, and the tries count. */
    s3_lock_now(now);
    no_sha = true;
    for (unsigned i = 0; i < 5; ++i)
        enter("1234");
    CHECK(s3_locked() && count() == 5 && view().wait == 30);
    no_sha = false;
    now += INT64_C(30) * SECOND;
    type("1234");
    press(S3_KEY_ENTER);
    s3_lock_step(now);
    no_sha = true;
    turns();
    CHECK(s3_locked() && count() == 6 && view().wait == 60);
    no_sha = false;

    /* A changed PIN that cannot be saved is the old one. */
    fresh();
    make("1234");
    s3_lock_ask(S3_LOCK_CHANGE, now);
    enter("1234");
    CHECK(s3_store_flush());
    enter("5555");
    type("5555");
    reset_io();
    nor.fail_change = 1;
    press(S3_KEY_ENTER);
    turns();
    CHECK(view().says == S3_LOCK_SAYS_UNSAVED && s3_lock_set());
    restart();
    enter("1234");
    CHECK(!s3_locked());
}

/* An app has taken every byte it can get, and goes on saving. Each try is still
 * counted in flash, the PIN changes, and the right one opens. */
static void full(void)
{
    static uint8_t filler[1024];
    fresh();
    make("1234");
    char name[] = "a";
    /* As large as they come, then down to the last byte. */
    for (size_t n = sizeof filler; n; n = n > 1 ? n / 2 : 0)
        while (s3_app_save("greedy", name, filler, n))
            ++*name;
    CHECK(s3_store_free() < 35 && s3_store_flush());
    restart();
    for (unsigned i = 1; i < 5; ++i) {
        memset(filler, (int)i, sizeof filler);
        s3_app_save("greedy", "a", filler, sizeof filler);
        CHECK(!s3_app_save("greedy", "z", filler, 40));
        type("0000");
        press(S3_KEY_ENTER);
        CHECK(s3_storage() == S3_FLASH);
        restart(); /* The power goes before the answer. */
        CHECK_EQ(count(), i);
    }
    enter("1234");
    CHECK(!s3_locked() && !count());
    CHECK(s3_lock_choose(S3_LOCK_FIVE));
    s3_lock_ask(S3_LOCK_CHANGE, now);
    enter("1234");
    enter("87654321");
    enter("87654321");
    CHECK(view().shows == S3_LOCK_AWAY && s3_store_flush());
    restart();
    enter("87654321");
    CHECK(!s3_locked() && s3_lock_when() == S3_LOCK_FIVE);
}

/* The flash itself fails: the count and the wait hold while the device is on,
 * and the owner is not shut out. */
static void worn(void)
{
    fresh();
    make("1234");
    s3_lock_now(now);
    reset_io();
    nor.fail_change = 1;
    for (unsigned i = 0; i < 5; ++i)
        enter("0000");
    CHECK(s3_storage() == S3_FAILED && s3_locked() && view().wait == 30);
    enter("1234");
    CHECK(s3_locked());
    now += INT64_C(30) * SECOND;
    enter("1234");
    CHECK(!s3_locked());
}

/* A check that takes no longer than expected says nothing. */
static void unsaid(void)
{
    fresh();
    make("1234");
    s3_lock_now(now);
    type("1234");
    press(S3_KEY_ENTER);
    CHECK(s3_lock_working() && !view().working && view().typed == 4);
    CHECK_EQ(view().next, now + 400000);
    now += 399999;
    key('5', OS_PRESS); /* No key puts it off. */
    CHECK(!view().working);
    now += 1;
    CHECK(view().working && view().typed == 4);
    turns();
    CHECK(!s3_locked());
}

/* When it locks: dark for long enough, never beside work, then once that ends. */
static void darkness(void)
{
    static const int64_t need[] = {0, 60, 300};
    for (unsigned when = 0; when < S3_LOCK_WHENS; ++when) {
        fresh();
        make("1234");
        CHECK(s3_lock_choose(when));
        CHECK(!s3_lock_tick(now, -1, false) && !s3_locked());
        if (when == S3_LOCK_START) {
            CHECK(!s3_lock_tick(now, INT64_MAX, false) && !s3_locked());
        } else {
            int64_t dark = need[when] * SECOND;
            CHECK(!dark || (!s3_lock_tick(now, dark - 1, false) && !s3_locked()));
            CHECK(!s3_lock_tick(now, dark, true) && !s3_locked());
            /* Lit again meanwhile: it still owes it. */
            CHECK(!s3_lock_tick(now, -1, true) && !s3_locked());
            CHECK(s3_lock_tick(now, -1, false) && s3_locked());
            enter("1234");
            CHECK(!s3_locked() && !s3_lock_tick(now, -1, false));
            CHECK(s3_lock_tick(now, dark, false) && s3_locked());
            CHECK(!s3_lock_tick(now, dark, false)); /* Once. */
        }
        s3_store_flush();
        restart();
        CHECK(s3_locked()); /* Every start, whatever is chosen. */
    }
    fresh();
    make("1234");
    s3_lock_later();
    CHECK(!s3_lock_tick(now, -1, true) && s3_lock_tick(now, -1, false) && s3_locked());
}

static void keys(void)
{
    fresh();
    make("1234");
    /* Held as it locks: whoever got the press hears of the release, and of
     * nothing else. */
    CHECK_EQ(key('w', OS_PRESS), S3_LOCK_PASS);
    s3_lock_now(now);
    CHECK_EQ(key('w', OS_REPEAT), S3_LOCK_KEPT);
    CHECK_EQ(key('w', OS_RELEASE), S3_LOCK_PASS);
    /* Every other key does nothing on the clock. */
    static const uint16_t others[] = {'a', ' ', S3_KEY_UP, S3_KEY_DOWN, S3_KEY_LEFT, S3_KEY_RIGHT, S3_KEY_TAB,
                                      S3_KEY_ESC, S3_KEY_BACKSPACE, OS_KEY_DELETE, 0x105, '-', 'l'};
    for (unsigned i = 0; i < sizeof others / sizeof *others; ++i)
        for (int kind = OS_PRESS; kind <= OS_RELEASE; ++kind) {
            CHECK_EQ(key(others[i], (os_key_kind_t)(kind == OS_PRESS ? OS_PRESS : kind == OS_RELEASE ? OS_RELEASE : OS_REPEAT)),
                     S3_LOCK_KEPT);
            CHECK(view().shows == S3_LOCK_CLOCK);
        }
    /* A digit is the first of the PIN, Enter shows an empty one. */
    press('7');
    CHECK(view().shows == S3_LOCK_PIN && view().typed == 1);
    press(S3_KEY_ESC);
    CHECK(view().shows == S3_LOCK_CLOCK);
    press(S3_KEY_ENTER);
    CHECK(view().shows == S3_LOCK_PIN && !view().typed);
    /* Ten seconds without a key. */
    type("12");
    now += INT64_C(10) * SECOND - 1;
    CHECK(!s3_lock_tick(now, -1, false) && view().typed == 2);
    now += 1;
    CHECK(s3_lock_tick(now, -1, false) && view().shows == S3_LOCK_CLOCK && s3_locked());
    enter("34"); /* The two before are gone. */
    CHECK(s3_locked() && view().typed == 2 && !count());
    press(S3_KEY_ESC);
    /* The Enter that opened it is still down: neither its repeats nor its end
     * are for what is behind. */
    type("1234");
    CHECK_EQ(key(S3_KEY_ENTER, OS_PRESS), S3_LOCK_DID);
    turns();
    CHECK(!s3_locked());
    CHECK_EQ(key(S3_KEY_ENTER, OS_REPEAT), S3_LOCK_KEPT);
    CHECK_EQ(key('b', OS_PRESS), S3_LOCK_PASS);
    CHECK_EQ(key(S3_KEY_ENTER, OS_RELEASE), S3_LOCK_KEPT);
    CHECK_EQ(key('b', OS_RELEASE), S3_LOCK_PASS);
    CHECK_EQ(key(S3_KEY_ENTER, OS_PRESS), S3_LOCK_PASS);
    CHECK_EQ(key(S3_KEY_ENTER, OS_RELEASE), S3_LOCK_PASS);
    /* A release that was lost does not cost the next stroke. */
    s3_lock_swallow('l');
    CHECK_EQ(key('l', OS_PRESS), S3_LOCK_PASS);
    CHECK_EQ(key('l', OS_REPEAT), S3_LOCK_PASS);
}

/* Erasing needs the choice and Enter twice within three seconds, and is not
 * offered before the first wait. */
static void erasing(void)
{
    fresh();
    make("1234");
    s3_lock_now(now);
    for (unsigned i = 0; i < 4; ++i)
        enter("0000");
    press(S3_KEY_TAB);
    CHECK(!view().asks && !view().offers);
    enter("0000");
    press(S3_KEY_TAB);
    CHECK(view().asks && !view().choice);
    press(S3_KEY_ENTER); /* Keep. */
    CHECK(!view().asks && !s3_lock_erases());
    press(S3_KEY_TAB);
    press(S3_KEY_RIGHT);
    CHECK_EQ(key(S3_KEY_ENTER, OS_PRESS), S3_LOCK_DID);
    CHECK_EQ(key(S3_KEY_ENTER, OS_REPEAT), S3_LOCK_KEPT); /* Held is not twice. */
    CHECK(view().again && !s3_lock_erases());
    key(S3_KEY_ENTER, OS_RELEASE);
    now += INT64_C(3) * SECOND;
    CHECK(!view().again);
    press(S3_KEY_ENTER);
    CHECK(view().again && !s3_lock_erases());
    press(S3_KEY_LEFT);
    press(S3_KEY_RIGHT);
    CHECK(!view().again);
    press(S3_KEY_ENTER);
    press(S3_KEY_ENTER);
    CHECK(s3_lock_erases() && s3_locked());
    s3_lock_erase_failed();
    CHECK(s3_locked() && view().says == S3_LOCK_SAYS_UNERASED);
    /* What the runtime then does takes the PIN away with all the rest. */
    CHECK(s3_app_save("notes", "x", "secret", 6) && s3_store_erase());
    restart();
    CHECK(!s3_lock_set() && !s3_locked() && !s3_app_load("notes", "x", NULL, 0));
}

/* ---- Pictures ---- */

static uint16_t shown[GFX_H][GFX_W];

/* As desktop.c composes them, 16 columns at a time, and once whole. */
static void draw(const desktop_t *d, unsigned columns)
{
    static _Alignas(16) uint8_t levels[GFX_W * GFX_ROWS / 2];
    for (unsigned x = 0; x < GFX_W; x += columns) {
        gfx_surface_t s;
        memset(levels, 0x5a, sizeof levels);
        gfx_surface_init(&s, levels, GFX_W, GFX_H, GFX_WHITE4);
        s.stride = (uint16_t)(columns / 2);
        s.pixels = (void *)((uintptr_t)levels - x / 2);
        s.clip = (gfx_rect_t){(int16_t)x, 0, (int16_t)columns, GFX_H};
        s3_lock_draw(&s, d);
        for (unsigned y = 0; y < GFX_H; ++y)
            for (unsigned i = 0; i < columns; ++i)
                shown[y][x + i] = gfx_grey(levels[(y * columns + i) / 2] >> (i & 1) * 4 & 15);
    }
}

static desktop_t desk = {.battery = 65};

static void picture(const char *name)
{
    static uint16_t whole[GFX_H][GFX_W];
    char path[80];
    desk.now = now;
    shell_time(&shell, s3_wall_utc(), now);
    s3_lock_prepare(&desk);
    draw(&desk, GFX_W);
    memcpy(whole, shown, sizeof shown);
    draw(&desk, 16);
    /* Curves may round a step differently at the edge of a window. */
    unsigned far = 0;
    for (unsigned y = 0; y < GFX_H; ++y)
        for (unsigned x = 0; x < GFX_W; ++x)
            far += abs((whole[y][x] & 31) - (shown[y][x] & 31)) > 3;
    CHECK_EQ(far, 0);
    /* Keep the longest texts in every language, and the rest in English and Polish. */
    const char *code = s3_preferences()->language;
    if (strcmp(code, "en") && strcmp(code, "pl") && strcmp(name, "again") && strcmp(name, "wait") &&
        strcmp(name, "erase") && strcmp(name, "news"))
        return;
    snprintf(path, sizeof path, "tests/screens/lock-%s-%.2s.png", name, s3_preferences()->language);
    CHECK(picture_same(path, *shown, GFX_W, GFX_H));
}

static inbox_t news;

static void unread(int count)
{
    inbox_clear(&news);
    while (count--)
        inbox_post(&news, count % 2 ? "tea" : "", 0, "Secret title", "Secret line", 0, 0);
}

static void language(const char *code)
{
    s3_preferences_t p = *s3_preferences();
    memcpy(p.language, code, sizeof p.language);
    CHECK(s3_preferences_apply(p));
    static const link_t link;
    static const shell_config_t config = {.link = &link, .inbox = &news};
    shell_settings_t s = {.done = true, .clock_24 = true, .brightness = 7, .volume = 5};
    memcpy(s.language, s3_preferences()->language, sizeof s.language);
    shell_start(&shell, &config, &s);
    shell_status(&shell, 65, 0);
}

static void pictures(void)
{
    for (unsigned l = 0; l < TEXT_LANGUAGES; ++l) {
        fresh();
        language(s3_text_codes[l]);
        s3_lock_ask(S3_LOCK_NEW, now);
        type("123");
        picture("new");
        type("4");
        picture("next");
        press(S3_KEY_ENTER);
        picture("again");
        enter("1235");
        picture("differ");
        no_random = true;
        enter("1234");
        enter("1234");
        picture("failed");
        no_random = false;
        press(S3_KEY_ESC);
        make("1234");
        s3_lock_ask(S3_LOCK_CHANGE, now);
        picture("present");
        s3_lock_now(now);
        picture("clock");
        notice = (s3_notice_t){.active = true, .title = "Eggs", .line = "secret", .alert = "Secret text"};
        picture("clock"); /* A card changes nothing, */
        shell.settings.volume = 0;
        shell.playing = true;
        shell.things[0] = SHELL_CARDS;
        shell.thing_count = 1;
        picture("clock"); /* nor a list that plays. */
        unread(3);
        picture("news"); /* Their number only, and a low battery stands before it. */
        shell_status(&shell, 9, 0);
        picture("low");
        unread(0);
        picture("low");
        shell_status(&shell, 65, 0);
        shell.playing = false;
        shell.thing_count = 0;
        notice.expired = true;
        notice.active = false;
        picture("rings");
        notice = (s3_notice_t){0};
        press(S3_KEY_ENTER);
        picture("empty");
        type("12");
        picture("short");
        type("34");
        picture("typed");
        type("5678");
        picture("eight");
        for (unsigned i = 0; i < 4; ++i)
            press(S3_KEY_BACKSPACE);
        press(S3_KEY_ENTER);
        now += SECOND;
        s3_lock_step(now);
        picture("checking");
        turns();
        s3_lock_now(now);
        enter("0000");
        picture("wrong");
        for (unsigned i = 0; i < 6; ++i) {
            now += INT64_C(300) * SECOND;
            enter("0000");
        }
        now += INT64_C(13) * SECOND;
        picture("wait");
        now += INT64_C(300) * SECOND;
        picture("offer");
        press(S3_KEY_TAB);
        picture("erase");
        press(S3_KEY_RIGHT);
        press(S3_KEY_ENTER);
        picture("erase-again");
        press(S3_KEY_ESC);
        s3_lock_erase_failed();
        picture("unerased");
        CHECK(s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, "?", 1));
        s3_lock_restore(now);
        press(S3_KEY_ENTER);
        picture("broken");
    }
    /* Every look of quiet home, and the two that would tell of an app. */
    fresh();
    language("en");
    make("1234");
    s3_lock_now(now);
    for (int face = 0; face < SHELL_LOOKS; ++face) {
        char name[24];
        shell.settings.face = (uint8_t)face;
        snprintf(name, sizeof name, "look-%d", face < SHELL_WEATHER ? face : 0);
        picture(name);
    }
    /* The longest number of them beside all the signs. */
    language("pl");
    shell_status(&shell, 65, 3);
    unread(12);
    for (int face = 0; face < SHELL_WEATHER; ++face) {
        char name[24];
        shell.settings.face = (uint8_t)face;
        snprintf(name, sizeof name, "look-news-%d", face);
        picture(name);
    }
    unread(0);
}

int main(void)
{
    nothing_without_a_pin();
    setting();
    changing();
    tries();
    broken_off();
    restarts();
    cut();
    damaged();
    compare();
    refused();
    full();
    worn();
    unsaid();
    darkness();
    keys();
    erasing();
    pictures();
    TEST_END();
}
