/* Notifications without a screen: their order, what makes room, tags, time, switches, records. */
#include "inbox/inbox.h"
#include "test.h"

#include <string.h>

#define NOON 1798545600u /* A day in 2026, noon in UTC. */

static inbox_t in;

/* A store as the device has one: whole records, and it can be full. */
static struct {
    uint8_t bytes[INBOX_RECORD];
    size_t size;
} kept[INBOX_RECORDS];
static size_t room_left = 3 * INBOX_RECORD;
static int saves;

static size_t load(int record, uint8_t to[INBOX_RECORD])
{
    memcpy(to, kept[record].bytes, kept[record].size);
    return kept[record].size;
}

static bool save(int record, const uint8_t *from, size_t size)
{
    size_t all = size;
    for (int i = 0; i < INBOX_RECORDS; i++)
        all += i == record ? 0 : kept[i].size;
    saves++;
    CHECK(size <= INBOX_RECORD);
    CHECK(size != kept[record].size || memcmp(from, kept[record].bytes, size)); /* Only changes. */
    if (size > kept[record].size && all > room_left)
        return false;
    memcpy(kept[record].bytes, from, size);
    kept[record].size = size;
    return true;
}
static const inbox_store_t store = {load, save};

static void restart(void)
{
    memset(&in, 0xA5, sizeof in);
    inbox_start(&in, &store);
}

static void fresh(void)
{
    memset(kept, 0, sizeof kept);
    room_left = 3 * INBOX_RECORD;
    restart();
}

static int waiting(void)
{
    inbox_entry_t e;
    int n = 0;
    while (inbox_waiting(&in, n, &e))
        n++;
    return n;
}

static inbox_result_t now(const char *app, unsigned tag, const char *title)
{
    return inbox_post(&in, app, (uint16_t)tag, title, "line", 0, NOON);
}

static inbox_result_t later(const char *app, unsigned tag, const char *title, unsigned seconds)
{
    return inbox_post(&in, app, (uint16_t)tag, title, "line", (int64_t)NOON + seconds, NOON);
}

static bool titles(bool waits, const char *want)
{
    char all[1024] = "";
    inbox_entry_t e;
    for (int i = 0; waits ? inbox_waiting(&in, i, &e) : i < in.come_n; i++) {
        strcat(all, i ? " " : "");
        strcat(all, waits ? e.title : in.come[i].title);
    }
    if (strcmp(all, want))
        printf("  got \"%s\", want \"%s\"\n", all, want);
    return !strcmp(all, want);
}
#define CAME(want)  CHECK(titles(false, want))
#define WAITS(want) CHECK(titles(true, want))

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
    /* Twelve: the oldest read one goes first, then the oldest. */
    fresh();
    for (int i = 0; i < 12; i++) {
        name[0] = (char)('a' + i);
        app[0] = (char)('1' + i / 4);
        now(app, 0, name);
    }
    in.come[5].flags = 0; /* g */
    in.come[9].flags = 0; /* c */
    now("new", 0, "m");
    CAME("m l k j i h g f e d b a");
    now("new", 0, "n");
    CAME("n m l k j i h f e d b a");
    now("new", 0, "o");
    CAME("o n m l k j i h f e d b");
    /* The place of its own app is made first, also when the list is full. */
    for (int i = 0; i < 6; i++) {
        name[0] = (char)('p' + i);
        now("new", 0, name);
    }
    CAME("u t s r q p o n l k j i");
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
    CHECK_EQ(waiting(), INBOX_WAIT_MAX);
    inbox_entry_t e;
    CHECK(inbox_waiting(&in, 0, &e) && !strcmp(e.title, "again") && e.tag == 3);
    CHECK(!strcmp(e.app, "two") && !strcmp(e.line, "line") && e.at == NOON + 1);
    CHECK(!inbox_waiting(&in, -1, &e) && !inbox_waiting(&in, INBOX_WAIT_MAX, &e));
    /* A free place in the first record is found again. */
    inbox_cancel(&in, "one", 0);
    CHECK_EQ(waiting(), 8);
    CHECK_EQ(later("three", 0, "w", 5), INBOX_WAITS);
    CHECK(kept[0].size > 1);

    /* More can be due at once than the list holds: the newest stay, and only they are counted. */
    fresh();
    for (int i = 0; i < 16; i++) {
        name[0] = (char)('a' + i);
        CHECK_EQ(later(i % 2 ? "one" : "two", 0, name, 1 + (unsigned)i), INBOX_WAITS);
    }
    CHECK_EQ(due(60, 0), 12);
    CAME("p o n m l k j i h g f e");
    WAITS("");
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
    saves = 0;
    CHECK_EQ(later("tea", 9, "i", 30), INBOX_SAME);
    CHECK_EQ(saves, 0);
    CHECK_EQ(later("tea", 9, "i", 31), INBOX_WAITS);
    CHECK_EQ(saves, 1);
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
    saves = 0;
    CHECK_EQ(now("tea", 0, ""), INBOX_REFUSED);
    CHECK_EQ(now("tea", 0, NULL), INBOX_REFUSED);
    CHECK_EQ(now("tea", 0, " \n "), INBOX_REFUSED);
    CHECK_EQ(inbox_post(&in, "tea", 0, "a", NULL, -1, NOON), INBOX_REFUSED);
    CHECK_EQ(inbox_post(&in, "tea", 0, "a", NULL, 1LL << 32, NOON), INBOX_REFUSED);
    CHECK_EQ(inbox_post(&in, "tea", 0, "a", NULL, NOON, 0), INBOX_REFUSED); /* No clock. */
    CHECK_EQ(in.come_n + waiting() + saves, 0);
    CHECK_EQ(inbox_post(&in, "tea", 0, "a", NULL, 0, 0), INBOX_CAME); /* Now needs none. */
    CHECK_EQ(in.come[0].at, 0);
    /* Without a store nothing can wait, and the rest works. */
    memset(&in, 0, sizeof in);
    CHECK_EQ(later("tea", 0, "a", 5), INBOX_REFUSED);
    CHECK_EQ(now("tea", 0, "a"), INBOX_CAME);
    CHECK(inbox_mute(&in, "tea"));
}

/* No room: the call says so, and what was there before is as it was. */
static void full_store(void)
{
    fresh();
    CHECK_EQ(later("tea", 1, "a", 10), INBOX_WAITS);
    CHECK_EQ(now("tea", 2, "b"), INBOX_CAME);
    room_left = kept[0].size + 5;
    CHECK_EQ(later("tea", 0, "c", 20), INBOX_REFUSED);
    CHECK_EQ(later("tea", 2, "d", 20), INBOX_REFUSED);
    CHECK_EQ(later("tea", 1, "a much longer title", 30), INBOX_REFUSED);
    WAITS("a");
    CAME("b");
    CHECK_EQ(later("tea", 1, "e", 30), INBOX_WAITS);
    WAITS("e");
    restart();
    WAITS("e");
    CHECK_EQ(due(30, 0), 1);
    CAME("e");
    CHECK_EQ(kept[0].size, 0);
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
    saves = 0;
    CHECK_EQ(due(9, 100), 0);
    CHECK_EQ(saves, 0);
    CHECK_EQ(due(10, 101), 1);
    CHECK_EQ(saves, 1);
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
    saves = 0;
    CHECK(inbox_mute(&in, "tea"));
    CHECK(inbox_mute(&in, "tea"));
    CHECK_EQ(saves, 1);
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
    saves = 0;
    inbox_set(&in, true, false);
    inbox_set(&in, true, false);
    CHECK_EQ(saves, 1);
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

/* `n` entries with texts of these lengths, all in their places. */
static int crafted(int n, uint8_t app, uint8_t title, uint8_t line, uint32_t at)
{
    fresh();
    uint8_t *to = kept[0].bytes;
    *to++ = 1;
    for (int i = 0; i < n; i++) {
        const uint8_t head[] = {(uint8_t)at, (uint8_t)(at >> 8), (uint8_t)(at >> 16), (uint8_t)(at >> 24),
                                0, 0, app, title, line};
        memcpy(to, head, sizeof head);
        memset(to + sizeof head, 'w', (size_t)app + title + line);
        to += sizeof head + app + title + line;
    }
    kept[0].size = (size_t)(to - kept[0].bytes);
    restart();
    return waiting();
}

/* Records in which only one thing is wrong. */
static void one_wrong(void)
{
    CHECK_EQ(crafted(8, 15, 47, 47, NOON), 8);
    CHECK_EQ(crafted(8, 0, 1, 0, 1), 8);
    CHECK_EQ(crafted(9, 0, 1, 0, NOON), 0);
    CHECK_EQ(crafted(1, 16, 1, 0, NOON), 0);
    CHECK_EQ(crafted(1, 3, 0, 1, NOON), 0);
    CHECK_EQ(crafted(1, 3, 48, 1, NOON), 0);
    CHECK_EQ(crafted(1, 3, 1, 48, NOON), 0);
    CHECK_EQ(crafted(2, 3, 1, 1, 0), 0);
    CHECK_EQ(in.next, 0);
}

static void records(void)
{
    char title[60];
    inbox_entry_t was[INBOX_WAIT_MAX], e;
    /* The largest there can be. */
    memset(title, 'w', sizeof title);
    title[59] = 0;
    fresh();
    for (unsigned i = 0; i < 16; i++)
        CHECK_EQ(inbox_post(&in, i % 2 ? "fifteen-bytes-1" : "fifteen-bytes-2", (uint16_t)(0xFF00 + i),
                            title, title, NOON + 1000 - (int64_t)i, NOON), INBOX_WAITS);
    CHECK_EQ(kept[0].size, 1 + 8 * (9 + 15 + 47 + 47));
    CHECK_EQ(kept[1].size, kept[0].size);
    for (int i = 0; i < INBOX_WAIT_MAX; i++)
        CHECK(inbox_waiting(&in, i, &was[i]) && was[i].at == NOON + 985u + (unsigned)i);
    restart();
    for (int i = 0; i < INBOX_WAIT_MAX; i++)
        CHECK(inbox_waiting(&in, i, &e) && !memcmp(&e, &was[i], sizeof e));
    /* What was due while the device was off comes at the start with its own time. */
    CHECK_EQ(due(990, 0), 6);
    CHECK_EQ(in.come[0].at, NOON + 990);
    CHECK_EQ(in.come[5].at, NOON + 985);
    CHECK_EQ(waiting(), 10);
    restart();
    CHECK_EQ(waiting(), 10);
    CHECK_EQ(due(990, 0), 0);

    /* Every shorter record is refused whole, and so is every wrong byte. */
    fresh();
    for (unsigned i = 0; i < 8; i++)
        inbox_post(&in, "fifteen-bytes-1", 0, title, title, NOON + 10 + (int64_t)i, NOON);
    size_t n = kept[0].size;
    for (size_t cut = 0; cut < n; cut++) {
        kept[0].size = cut;
        restart();
        CHECK_EQ(waiting(), cut % 118 == 1 ? (int)(cut / 118) : 0);
    }
    kept[0].size = n;
    static const struct {
        int at;
        uint8_t wrong;
    } bad[] = {{0, 2}, {7, 16}, {8, 0}, {8, 48}, {9, 48}, {7, 200}, {8, 200}, {9, 200}, {10 + 20, 0}};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        uint8_t right = kept[0].bytes[bad[i].at];
        kept[0].bytes[bad[i].at] = bad[i].wrong;
        restart();
        CHECK_EQ(waiting(), 0);
        CHECK_EQ(due(100, 0), 0);
        kept[0].bytes[bad[i].at] = right;
    }
    restart();
    CHECK_EQ(waiting(), 8);
    /* The place of a damaged one is used again. */
    kept[0].bytes[0] = 9;
    restart();
    CHECK_EQ(later("tea", 0, "a", 5), INBOX_WAITS);
    WAITS("a");

    fresh();
    inbox_set(&in, true, true);
    inbox_mute(&in, "tea");
    inbox_mute(&in, "fifteen-bytes-1");
    n = kept[INBOX_SWITCHES].size;
    CHECK_EQ(n, 34);
    restart();
    CHECK(in.quiet && in.silent && in.muted_n == 2);
    CHECK(inbox_is_muted(&in, "tea") && inbox_is_muted(&in, "fifteen-bytes-1"));
    kept[INBOX_SWITCHES].size = n - 1;
    restart();
    CHECK(!in.quiet && !in.muted_n);
    kept[INBOX_SWITCHES].size = n;
    kept[INBOX_SWITCHES].bytes[33] = 'x'; /* No end. */
    restart();
    CHECK(!in.quiet && !in.muted_n);
    kept[INBOX_SWITCHES].bytes[33] = 0;
    restart();
    inbox_unmute(&in, "tea");
    inbox_unmute(&in, "fifteen-bytes-1");
    inbox_set(&in, false, false);
    CHECK_EQ(kept[INBOX_SWITCHES].size, 0);
}

/* Any order of calls leaves the records and the time of the next as a plain list would have them. */
static void any_order(void)
{
    static struct {
        uint32_t at;
        uint16_t tag;
        int app;
        bool used;
    } list[INBOX_WAIT_MAX];
    static const char *const apps[] = {"tea", "day", "", "fifteen-bytes-1"};
    unsigned seed = 7, clock = 100;
    int refused = 0, taken = 0;
    fresh();
    memset(list, 0, sizeof list);
    for (int step = 0; step < 20000; step++) {
        seed = seed * 1103515245u + 12345u;
        unsigned dice = seed >> 8, app = dice % 4, tag = dice / 4 % 6, what = dice / 32 % 16;
        if (what < 10) {
            unsigned after = 1 + dice / 1024 % 60;
            int same = -1, spare = -1, n = 0, of = 0;
            for (int i = 0; i < INBOX_WAIT_MAX; i++) {
                if (!list[i].used) {
                    spare = i;
                    continue;
                }
                n++;
                of += list[i].app == (int)app;
                if (list[i].app == (int)app && tag && list[i].tag == tag)
                    same = i;
            }
            inbox_result_t r = later(apps[app], tag, "t", clock + after);
            if (same < 0 && (n == INBOX_WAIT_MAX || of == INBOX_PER_APP)) {
                CHECK_EQ(r, INBOX_REFUSED);
                refused++;
            } else {
                int i = same >= 0 ? same : spare;
                CHECK_EQ(r, same >= 0 && list[i].at == NOON + clock + after ? INBOX_SAME : INBOX_WAITS);
                list[i].at = NOON + clock + after;
                list[i].tag = (uint16_t)tag;
                list[i].app = (int)app;
                list[i].used = true;
                taken++;
            }
        } else if (what < 12) {
            inbox_cancel(&in, apps[app], (uint16_t)tag);
            for (int i = 0; i < INBOX_WAIT_MAX; i++)
                list[i].used &= list[i].app != (int)app || (tag && list[i].tag != tag);
        } else if (what < 13) {
            restart();
        } else {
            clock += dice / 1024 % 8;
            int n = 0;
            for (int i = 0; i < INBOX_WAIT_MAX; i++)
                if (list[i].used && list[i].at <= NOON + clock) {
                    list[i].used = false;
                    n++;
                }
            CHECK_EQ(due(clock, clock), n < INBOX_MAX ? n : INBOX_MAX);
        }
        uint32_t next = 0;
        int n = 0;
        for (int i = 0; i < INBOX_WAIT_MAX; i++)
            if (list[i].used) {
                n++;
                next = !next || list[i].at < next ? list[i].at : next;
            }
        CHECK_EQ(in.next, next);
        if (step % 16 == 0)
            CHECK_EQ(waiting(), n);
    }
    CHECK(refused > 100 && taken > 1000);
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
    full_store();
    records();
    one_wrong();
    any_order();
    TEST_END();
}
