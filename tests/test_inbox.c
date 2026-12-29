/* Notifications without a screen: their order, what makes room, tags, time, switches, records. */
#include "inbox/inbox.h"
#include "test.h"

#include <string.h>

#define NOON 1798545600u /* A day in 2026, noon in UTC. */

static inbox_t in;

static void fresh(void)
{
    memset(&in, 0, sizeof in);
}

static inbox_result_t now(const char *app, unsigned tag, const char *title)
{
    return inbox_post(&in, app, (uint16_t)tag, title, "line", 0, NOON);
}

static inbox_result_t later(const char *app, unsigned tag, const char *title, unsigned seconds)
{
    return inbox_post(&in, app, (uint16_t)tag, title, "line", (int64_t)NOON + seconds, NOON);
}

static bool titles(const inbox_entry_t *list, int n, const char *want)
{
    char all[1024] = "";
    for (int i = 0; i < n; i++) {
        strcat(all, i ? " " : "");
        strcat(all, list[i].title);
    }
    if (strcmp(all, want))
        printf("  got \"%s\", want \"%s\"\n", all, want);
    return !strcmp(all, want);
}
#define CAME(want)  CHECK(titles(in.come, in.come_n, want))
#define WAITS(want) CHECK(titles(in.waiting, in.waiting_n, want))

static int due(unsigned seconds, unsigned up)
{
    bool loud;
    return inbox_due(&in, NOON + seconds, up, &loud);
}

static bool loud(unsigned seconds, unsigned up)
{
    bool is;
    inbox_due(&in, NOON + seconds, up, &is);
    return is;
}

static void order(void)
{
    fresh();
    CHECK_EQ(now("tea", 0, "a"), INBOX_CAME);
    CHECK_EQ(now("tea", 0, "b"), INBOX_CAME);
    CHECK_EQ(now("", 0, "c"), INBOX_CAME);
    CAME("c b a");
    CHECK_EQ(in.come[0].at, NOON);
    CHECK_EQ(inbox_unread(&in), 3);
    inbox_remove(&in, 1);
    CAME("c a");
    inbox_remove(&in, 2);
    inbox_remove(&in, -1);
    CAME("c a");
    inbox_clear(&in);
    CAME("");
    /* Soonest first, and in the order they were posted when the time is one. */
    later("tea", 0, "late", 90);
    later("tea", 0, "soon", 30);
    later("day", 0, "also", 30);
    later("tea", 0, "next", 60);
    WAITS("soon also next late");
    CHECK_EQ(in.come_n, 0);
    /* A time that has passed comes at once and keeps its time. */
    CHECK_EQ(inbox_post(&in, "tea", 0, "past", NULL, NOON - 60, NOON), INBOX_CAME);
    CHECK_EQ(in.come[0].at, NOON - 60);
    CHECK(!in.come[0].line[0]);
}

static void room(void)
{
    char name[4] = "a", app[8] = "one";
    fresh();
    /* Eight of one app, then its own oldest goes, and nobody else's. */
    now("other", 0, "x");
    for (int i = 0; i < 9; i++) {
        name[0] = (char)('a' + i);
        now("one", 0, name);
    }
    CAME("i h g f e d c b x");
    /* Sixteen: the oldest read one goes first, then the oldest. */
    fresh();
    for (int i = 0; i < 16; i++) {
        name[0] = (char)('a' + i);
        app[0] = (char)('1' + i / 4);
        now(app, 0, name);
    }
    in.come[5].flags = 0;  /* k */
    in.come[12].flags = 0; /* d */
    now("new", 0, "q");
    CAME("q p o n m l k j i h g f e c b a");
    now("new", 0, "r");
    CAME("r q p o n m l j i h g f e c b a");
    now("new", 0, "s");
    CAME("s r q p o n m l j i h g f e c b");
    /* The place of its own app is made first, also when the list is full. */
    for (int i = 0; i < 6; i++) {
        name[0] = (char)('t' + i);
        now("new", 0, name);
    }
    CAME("y x w v u t s r p o n m l j i h");
    CHECK_EQ(in.come_n, INBOX_MAX);

    /* Waiting ones never push another out. */
    fresh();
    for (unsigned i = 0; i < 8; i++)
        CHECK_EQ(later("one", 0, "w", 10 + i), INBOX_WAITS);
    CHECK_EQ(later("one", 0, "ninth", 5), INBOX_REFUSED);
    for (unsigned i = 0; i < 8; i++)
        CHECK_EQ(later("two", i + 1, "w", 10 + i), INBOX_WAITS);
    CHECK_EQ(later("three", 0, "w", 5), INBOX_REFUSED);
    /* One with a known tag needs no place. */
    CHECK_EQ(later("two", 3, "again", 1), INBOX_WAITS);
    CHECK_EQ(in.waiting_n, INBOX_MAX);
    CHECK(!strcmp(in.waiting[0].title, "again"));
}

static void tags(void)
{
    fresh();
    now("tea", 7, "a");
    now("tea", 0, "b");
    now("day", 7, "c");
    now("tea", 7, "d");
    CAME("d c b");
    now("tea", 0, "e");
    CAME("e d c b");
    later("tea", 7, "f", 60);
    CAME("e c b"); /* What came with the tag is out of date. */
    WAITS("f");
    later("tea", 7, "g", 30);
    WAITS("g");
    now("tea", 7, "h"); /* And what waits with it, too. */
    WAITS("");
    CAME("h e c b");

    later("tea", 9, "i", 30);
    in.keep = 0;
    CHECK_EQ(later("tea", 9, "i", 30), INBOX_SAME);
    CHECK_EQ(in.keep, 0);
    CHECK_EQ(later("tea", 9, "i", 31), INBOX_WAITS);
    CHECK_EQ(in.keep, INBOX_KEEP_WAITING);
    CHECK_EQ(later("tea", 9, "j", 31), INBOX_WAITS);
    WAITS("j");

    inbox_alarm(&in, "tea", "ring", "tea", NOON);
    inbox_cancel(&in, "tea", 7);
    CAME("ring e c b");
    WAITS("j");
    inbox_cancel(&in, "tea", 0); /* All it posted. Its alarm is not one of them. */
    CAME("ring c");
    WAITS("");
}

static void refused(void)
{
    fresh();
    CHECK_EQ(now("tea", 0, ""), INBOX_REFUSED);
    CHECK_EQ(now("tea", 0, NULL), INBOX_REFUSED);
    CHECK_EQ(now("tea", 0, " \n "), INBOX_REFUSED);
    CHECK_EQ(inbox_post(&in, "tea", 0, "a", NULL, -1, NOON), INBOX_REFUSED);
    CHECK_EQ(inbox_post(&in, "tea", 0, "a", NULL, 1LL << 32, NOON), INBOX_REFUSED);
    CHECK_EQ(inbox_post(&in, "tea", 0, "a", NULL, NOON, 0), INBOX_REFUSED); /* No clock. */
    CHECK_EQ(in.come_n + in.waiting_n + in.keep, 0);
    CHECK_EQ(inbox_post(&in, "tea", 0, "a", NULL, 0, 0), INBOX_CAME); /* Now needs none. */
    CHECK_EQ(in.come[0].at, 0);
}

/* 47 bytes, never half a letter. */
static void cut(void)
{
    char text[80];
    fresh();
    for (int lead = 0; lead < 4; lead++) {
        /* ą has two bytes, € three. */
        memset(text, 'a', (size_t)lead);
        text[lead] = 0;
        while (strlen(text) < 60)
            strcat(text, "ą");
        now("tea", 1, text);
        CHECK_EQ(strlen(in.come[0].title), lead % 2 ? 47 : 46);
        CHECK(!strncmp(in.come[0].title, text, strlen(in.come[0].title)));
        text[lead] = 0;
        while (strlen(text) < 60)
            strcat(text, "€");
        now("tea", 1, text);
        CHECK_EQ(strlen(in.come[0].title), lead + (47 - lead) / 3 * 3);
    }
    memset(text, 'b', 47);
    text[47] = 0;
    now("tea", 1, text);
    CHECK_EQ(strlen(in.come[0].title), 47);
    now("tea", 1, "one\ntwo\tthree");
    CHECK(!strcmp(in.come[0].title, "one two three"));
}

static void time_passes(void)
{
    fresh();
    later("tea", 0, "a", 10);
    later("day", 0, "b", 20);
    later("day", 0, "c", 30);
    CHECK_EQ(due(9, 100), 0);
    in.keep = 0;
    CHECK_EQ(due(10, 101), 1);
    CHECK_EQ(in.keep, INBOX_KEEP_WAITING);
    CAME("a");
    CHECK_EQ(in.come[0].at, NOON + 10);
    CHECK_EQ(inbox_unread(&in), 1);
    /* No clock: they wait. A clock set back: they wait longer. */
    bool l;
    CHECK_EQ(inbox_due(&in, 0, 102, &l), 0);
    CHECK_EQ(inbox_due(&in, NOON - 86400, 103, &l), 0);
    WAITS("b c");
    /* A clock that jumps ahead lets in all, each with its own time. */
    CHECK_EQ(due(86400, 104), 2);
    CAME("c b a");
    CHECK_EQ(in.come[1].at, NOON + 20);
}

/* An app that posts in a loop makes one banner and one sound in thirty seconds. */
static void loop(void)
{
    fresh();
    int heard = 0;
    for (unsigned s = 1; s <= 60; s++) {
        later("spam", 0, "x", s);
        heard += loud(s, 1000 + s);
    }
    CHECK_EQ(heard, 2);
    CHECK_EQ(in.come_n, INBOX_PER_APP);
    /* Others are heard meanwhile, and the system always. */
    later("spam", 0, "x", 61);
    later("day", 0, "y", 61);
    CHECK(loud(61, 1062));
    later("spam", 0, "x", 62);
    CHECK(!loud(62, 1063));
    inbox_post(&in, "", 0, "z", NULL, NOON + 63, NOON);
    CHECK(loud(63, 1064));
    inbox_post(&in, "", 0, "z", NULL, NOON + 64, NOON);
    CHECK(loud(64, 1065));
    CHECK(!loud(65, 1066)); /* Nothing came. */
}

static void muting(void)
{
    char app[4] = "m0";
    fresh();
    later("tea", 0, "a", 10);
    later("day", 0, "b", 10);
    in.keep = 0;
    CHECK(inbox_mute(&in, "tea"));
    CHECK_EQ(in.keep, INBOX_KEEP_SWITCHES);
    CHECK(inbox_mute(&in, "tea"));
    CHECK_EQ(in.muted_n, 1);
    CHECK_EQ(now("tea", 0, "c"), INBOX_REFUSED);
    CHECK_EQ(due(10, 1), 1); /* What waited comes to nothing. */
    CAME("b");
    WAITS("");
    inbox_alarm(&in, "tea", "ring", "tea", NOON); /* An alarm rings all the same. */
    CAME("ring b");
    inbox_unmute(&in, "tea");
    inbox_unmute(&in, "tea");
    CHECK_EQ(now("tea", 0, "d"), INBOX_CAME);
    for (int i = 0; i < INBOX_MUTED; i++, app[1]++)
        CHECK(inbox_mute(&in, app));
    CHECK(!inbox_mute(&in, "tea"));
    CHECK(inbox_mute(&in, "m3"));
    CHECK(!inbox_mute(&in, "")); /* The system cannot be muted. */
    inbox_unmute(&in, "m3");
    CHECK(!inbox_is_muted(&in, "m3") && inbox_is_muted(&in, "m2") && inbox_is_muted(&in, "m4"));
    CHECK(inbox_mute(&in, "tea"));
    in.keep = 0;
    inbox_set(&in, true, false);
    CHECK_EQ(in.keep, INBOX_KEEP_SWITCHES);
    in.keep = 0;
    inbox_set(&in, true, false);
    CHECK_EQ(in.keep, 0);
}

static void reading(void)
{
    fresh();
    now("tea", 0, "a");
    inbox_alarm(&in, "tea", "b", "tea", NOON);
    inbox_alarm(&in, "day", "c", "day", NOON);
    inbox_alarm_done(&in, "tea");
    CHECK_EQ(inbox_unread(&in), 2);
    CHECK(inbox_seen(&in));
    CHECK(!inbox_seen(&in));
    CHECK_EQ(inbox_unread(&in), 0);
    CHECK(in.come[0].flags & INBOX_FRESH);
    CHECK(!(in.come[1].flags & INBOX_FRESH)); /* The one turned off by hand. */
    inbox_left(&in);
    CHECK(!(in.come[0].flags & INBOX_FRESH));
}

static void removed_app(void)
{
    fresh();
    now("tea", 0, "a");
    now("day", 0, "b");
    inbox_alarm(&in, "tea", "ring", "tea", NOON);
    later("tea", 0, "c", 10);
    later("day", 0, "d", 10);
    inbox_mute(&in, "tea");
    inbox_forget(&in, "tea");
    CAME("b");
    WAITS("d");
    CHECK_EQ(in.muted_n, 0);
}

static void records(void)
{
    static uint8_t one[2][INBOX_RECORD], switches[INBOX_RECORD];
    static inbox_t was;
    char title[60];
    fresh();
    CHECK_EQ(inbox_pack_waiting(&in, 0, one[0]), 0);
    CHECK_EQ(inbox_pack_switches(&in, switches), 0);
    /* The largest there can be. */
    memset(title, 'w', sizeof title);
    title[59] = 0;
    for (unsigned i = 0; i < 16; i++)
        inbox_post(&in, i % 2 ? "fifteen-bytes-1" : "fifteen-bytes-2", (uint16_t)(0xFF00 + i),
                   title, title, NOON + 1000 - (int64_t)i, NOON);
    size_t n = inbox_pack_waiting(&in, 0, one[0]), m = inbox_pack_waiting(&in, 1, one[1]);
    CHECK_EQ(n, 1 + 8 * (9 + 15 + 47 + 47));
    CHECK_EQ(m, n);
    was = in;
    fresh();
    CHECK(inbox_read_waiting(&in, one[0], n) && inbox_read_waiting(&in, one[1], m));
    CHECK_EQ(in.waiting_n, 16);
    CHECK(!memcmp(in.waiting, was.waiting, sizeof in.waiting));
    /* What was due while the device was off comes at the start with its own time. */
    CHECK_EQ(due(990, 0), 6);
    CHECK_EQ(in.come[0].at, NOON + 990);
    CHECK_EQ(in.come[5].at, NOON + 985);

    /* Every shorter record is refused whole, and so is every wrong length. */
    for (size_t cut = 0; cut < n; cut++) {
        fresh();
        bool ok = inbox_read_waiting(&in, one[0], cut);
        CHECK_EQ(ok, cut > 1 && (cut - 1) % 118 == 0);
        if (!ok)
            CHECK_EQ(in.waiting_n, 0);
    }
    for (int byte = 0; byte < 3; byte++) {
        uint8_t keep = one[0][7 + byte];
        one[0][7 + byte] = 200;
        fresh();
        CHECK(!inbox_read_waiting(&in, one[0], n));
        CHECK_EQ(in.waiting_n, 0);
        one[0][7 + byte] = keep;
    }
    /* A text with a NUL inside would come back shorter than it says. */
    one[0][10 + 20] = 0;
    CHECK(!inbox_read_waiting(&in, one[0], n));
    one[0][10 + 20] = 'w';
    one[0][0]++;
    CHECK(!inbox_read_waiting(&in, one[0], n));

    fresh();
    inbox_set(&in, true, true);
    inbox_mute(&in, "tea");
    inbox_mute(&in, "fifteen-bytes-1");
    n = inbox_pack_switches(&in, switches);
    CHECK_EQ(n, 34);
    fresh();
    CHECK(inbox_read_switches(&in, switches, n));
    CHECK(in.quiet && in.silent && in.muted_n == 2);
    CHECK(inbox_is_muted(&in, "tea") && inbox_is_muted(&in, "fifteen-bytes-1"));
    fresh();
    CHECK(!inbox_read_switches(&in, switches, n - 1));
    CHECK(!inbox_read_switches(&in, switches, 0));
    switches[33] = 'x'; /* No end. */
    CHECK(!inbox_read_switches(&in, switches, n));
    CHECK(!in.quiet && !in.muted_n);
}

int main(void)
{
    order();
    room();
    tags();
    refused();
    cut();
    time_passes();
    loop();
    muting();
    reading();
    removed_app();
    records();
    TEST_END();
}
