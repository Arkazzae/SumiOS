/* arena.c with a stand-in for every owner. Each answers as a script says:
 * which of the calls to it find it still at work. So an owner can let go
 * after n calls, never, or be back after it had let go. The arena is filled
 * with a pattern first and read byte for byte: it stays as it was until
 * READY, and is zero from then on and after a give. It is smaller than the
 * plan's header says (arena_block.h), and what is behind it stays. Each call to an owner is
 * one letter of a log. */
#include <limits.h>
#include <stdint.h>
#include <string.h>
#include "test.h"
#include "../app.h"
#include "../arena.h"
#include "../playback.h"
#include "../svc/room.h"
#include "../svc/stack.h"
#include "../svc/system.h"
#include "../svc/tasks.h"
#include "../svc/vpn.h"
#include "../wifi/system.h"
#ifdef S3_BLE
#include "../ble/system.h"
#endif
#include "package.h"
#include "arena_block.h"

enum { SIZE = ARENA_BYTES };
#define NONE SIZE_MAX

/* The owners that a take asks, each with its calls. */
enum { TASKS, PLAY, HEAP, USED, WAITING, LEASES, LENT, STACK, WIFI, PAGE, OWNERS };
static const char *const names[OWNERS] = {"tasks", "play", "heap", "connections used", "connections waited for",
                                          "leases", "memory lent", "TCP handles", "Wi-Fi", "page"};

/* Busy at the calls from `from` to before `to`, counted from 0. */
static struct {
    int from, to, calls;
} owner[OWNERS];

static char calls[256];
static size_t logged;
static bool refused, held;
/* What the arena holds now: the pattern, or zero. */
static bool zeroed;

static unsigned char pattern(size_t i)
{
    return (unsigned char)(i % 251 + 1);
}

static void fill(void)
{
    for (size_t i = 0; i < sizeof ram_arena; ++i)
        ram_arena[i] = pattern(i);
    zeroed = false;
}

/* The first byte that is not as `zero` says, NONE for none. Behind the
 * arena the guard keeps its pattern. */
static size_t differs(bool zero)
{
    for (size_t i = 0; i < sizeof ram_arena; ++i)
        if (ram_arena[i] != (zero && i < SIZE ? 0 : pattern(i)))
            return i;
    return NONE;
}

/* The whole arena is compared at every call to an owner, so that a write
 * before the last of them has answered is seen. */
static void note(char c)
{
    if (logged + 1 < sizeof calls)
        calls[logged++] = c;
    calls[logged] = 0;
    if (differs(zeroed) != NONE) {
        printf("at call '%c' of \"%s\": arena byte %zu is not %s\n", c, calls, differs(zeroed),
               zeroed ? "zero" : "as it was");
        ++test_failures;
        zeroed = differs(true) == NONE; /* one report, not one a call */
    }
}

static void forget(void)
{
    logged = 0;
    calls[0] = 0;
}

static bool busy(int k)
{
    int call = owner[k].calls++;
    return call >= owner[k].from && call < owner[k].to;
}

static void all_free(void)
{
    memset(owner, 0, sizeof owner);
}

static void script(int k, int from, int to)
{
    owner[k].from = from;
    owner[k].to = to;
}

/* ---- The owners ---------------------------------------------------------- */

void s3_play_refuse(bool refuse)
{
    note(refuse ? 'R' : 'r');
    refused = refuse;
}

void s3_play_stop(void)
{
    note('S');
    CHECK(refused && held); /* nothing new starts from here on */
}

bool s3_play_open(void)
{
    note('o');
    return busy(PLAY);
}

void svc_tasks_hold(bool hold, void (*except)(void *))
{
    note(hold ? 'H' : 'h');
    CHECK(!except);
    held = hold;
}

unsigned svc_tasks_end(void)
{
    note('T');
    return busy(TASKS) ? 2 : 0;
}

void svc_vpn_pause(void)
{
    note('P');
    CHECK(refused && held);
}

void svc_vpn_resume(void)
{
    note('V');
    held = false; /* it ends the hold */
}

unsigned svc_heap_used(void)
{
    note('m');
    return busy(HEAP);
}

svc_room_stats_t svc_room_stats(void)
{
    note('c');
    svc_room_stats_t s = {.waited = 3, .refused = 2, .reclaimed = 1};
    s.used = busy(USED);
    s.waiting = busy(WAITING);
    s.leases = busy(LEASES);
    s.lent = busy(LENT) ? 40000 : 0;
    return s;
}

void svc_stack_drop(void)
{
    note('D');
    CHECK_EQ(owner[TASKS].calls > 0, 1);
}

unsigned svc_stack_busy(void)
{
    note('b');
    return busy(STACK);
}

#ifdef S3_BLE
/* Built twice: this one is asked right before Wi-Fi, and is not in the log. */
static struct {
    bool busy, closed;
} ble;

bool s3_ble_close(unsigned who)
{
    CHECK_EQ(who, S3_BLE_FOR_ARENA);
    ble.closed = !ble.busy;
    return ble.closed;
}

void s3_ble_open(unsigned who)
{
    CHECK_EQ(who, S3_BLE_FOR_ARENA);
    ble.closed = false;
}

#endif

bool s3_wifi_close(unsigned who)
{
#ifdef S3_BLE
    CHECK(ble.closed);
#endif
    note('w');
    CHECK_EQ(who, S3_WIFI_FOR_ARENA);
    return !busy(WIFI);
}

void s3_wifi_open(unsigned who)
{
    note('W');
    CHECK_EQ(who, S3_WIFI_FOR_ARENA);
}

uint8_t *s3_app_buffer(unsigned size)
{
    static uint8_t page[16];
    note('A');
    CHECK_EQ(size, OS_APP_PAGE);
    return busy(PAGE) ? NULL : page;
}

/* ---- Cases --------------------------------------------------------------- */

/* A take with nothing in the way asks in this order. */
#define FIRST "RHSPTDwAoTmcbw"
/* Everything starts again in this order. */
#define AGAIN "WVr"

/* What a pass adds to the log while owner `k` is in the way: a step that is
 * done is not done again. The first pass has its start in front. */
static const char *stops_at(int k, bool first)
{
    static const char *const later[OWNERS] = {"T", "o", "oTm", "oTmc", "oTmc", "oTmc", "oTmc", "oTmcb",
                                              "w", "A"};
    static const char *const start[OWNERS] = {"RHSPT",        "RHSPTDwAo",    "RHSPTDwAoTm",  "RHSPTDwAoTmc",
                                              "RHSPTDwAoTmc", "RHSPTDwAoTmc", "RHSPTDwAoTmc", "RHSPTDwAoTmcb",
                                              "RHSPTDw",      "RHSPTDwA"};
    return first ? start[k] : later[k];
}

/* Nothing is handed out. */
static void none(void)
{
    size_t size = 1;
    CHECK(!s3_arena(&size));
    CHECK_EQ(size, 0);
    CHECK(!s3_arena_state());
}

static void handed_out(size_t state)
{
    size_t size = 0;
    unsigned char *block = s3_arena(&size), *top = s3_arena_state();
    CHECK(block == ram_arena);
    CHECK(top != NULL);
    /* The block and the state behind it, together the arena. The state is
     * as high as an address aligned to 16 allows. */
    CHECK(top == ram_arena + size);
    CHECK_EQ((uintptr_t)top % 16, 0);
    CHECK(size + state <= SIZE && SIZE - size - state < 16);
}

/* The take that answers READY, its arena zero. */
static void ready(uint32_t now, size_t state)
{
    CHECK_EQ(s3_arena_take(now, state), S3_ARENA_READY);
    CHECK_EQ(differs(true), NONE);
    zeroed = true;
    handed_out(state);
}

/* The app writes all of it, then the give: zero before anyone starts. */
static void give(void)
{
    fill();
    zeroed = true; /* what each owner must find */
    forget();
    s3_arena_give();
    CHECK(!strcmp(calls, AGAIN));
    CHECK_EQ(differs(true), NONE);
    CHECK(!refused && !held);
    none();
    fill();
}

static void at_once(void)
{
    all_free();
    fill();
    forget();
    none();
    ready(1000, 100);
    CHECK(!strcmp(calls, FIRST));
    CHECK(refused && held);

    /* A second take changes nothing, whatever it asks for. */
    size_t sizes[] = {100, 0, 8192, 9000};
    for (unsigned i = 0; i < 4; ++i) {
        forget();
        CHECK_EQ(s3_arena_take(2000, sizes[i]), S3_ARENA_REFUSED);
        CHECK(!strcmp(calls, ""));
        CHECK_EQ(differs(true), NONE);
        handed_out(100);
    }
    give();

    /* A second give, and one without a take, do nothing. */
    forget();
    s3_arena_give();
    s3_arena_give();
    CHECK(!strcmp(calls, ""));
    CHECK_EQ(differs(false), NONE);
    none();
}

static void sizes(void)
{
    static const size_t ok[] = {0, 1, 15, 16, 17, 8191, 8192};
    for (unsigned i = 0; i < sizeof ok / sizeof *ok; ++i) {
        all_free();
        fill();
        ready(5, ok[i]);
        unsigned char *top = s3_arena_state();
        size_t size;
        unsigned char *block = s3_arena(&size);
        /* The app's writes to one do not reach the other, and both fit. */
        memset(block, 0x11, size);
        memset(top, 0x22, ok[i]);
        CHECK(!size || (block[0] == 0x11 && block[size - 1] == 0x11));
        CHECK(!ok[i] || (top[0] == 0x22 && top[ok[i] - 1] == 0x22));
        CHECK(top + ok[i] <= ram_arena + SIZE);
        give();
    }
    static const size_t too_much[] = {8193, 8208, 65536, SIZE_MAX};
    for (unsigned i = 0; i < 4; ++i) {
        all_free();
        fill();
        forget();
        CHECK_EQ(s3_arena_take(5, too_much[i]), S3_ARENA_REFUSED);
        CHECK(!strcmp(calls, ""));
        CHECK_EQ(differs(false), NONE);
        none();
    }
}

/* While a take waits: another size and too large a one change nothing. */
static void other_size(void)
{
    all_free();
    script(PAGE, 0, 2);
    fill();
    CHECK_EQ(s3_arena_take(10, 64), S3_ARENA_WAIT);
    static const size_t others[] = {63, 65, 0, 8193};
    for (unsigned i = 0; i < 4; ++i) {
        forget();
        CHECK_EQ(s3_arena_take(11, others[i]), S3_ARENA_REFUSED);
        CHECK(!strcmp(calls, ""));
        CHECK_EQ(differs(false), NONE);
        none();
    }
    CHECK_EQ(s3_arena_take(12, 64), S3_ARENA_WAIT);
    ready(13, 64);
    give();
}

/* Each owner lets go only after some calls. */
static void after(void)
{
    for (int k = 0; k < OWNERS; ++k) {
        all_free();
        script(k, 0, 3);
        fill();
        for (int pass = 0; pass < 3; ++pass) {
            forget();
            CHECK_EQ(s3_arena_take(100 + (uint32_t)pass, 32), S3_ARENA_WAIT);
            if (strcmp(calls, stops_at(k, !pass)))
                printf("%s, pass %d: \"%s\"\n", names[k], pass, calls), ++test_failures;
            CHECK_EQ(differs(false), NONE);
            none();
        }
        ready(103, 32);
        give();
    }
}

/* Each owner stays busy: REFUSED 1,000 ms after the second call and not before,
 * and in that call everything goes back. The clock starts where `since` says.
 * The first call has a time from `before` that, as after a copy from the card. */
static void never(uint32_t since, uint32_t before)
{
    for (int k = 0; k < OWNERS; ++k) {
        all_free();
        script(k, 0, INT_MAX);
        fill();
        CHECK_EQ(s3_arena_take(since - before, 32), S3_ARENA_WAIT);
        static const uint32_t at[] = {0, 1, 2, 255, 256, 500, 998, 999};
        for (unsigned i = 0; i < sizeof at / sizeof *at; ++i) {
            forget();
            s3_arena_t got = s3_arena_take(since + at[i], 32);
            if (got != S3_ARENA_WAIT || strcmp(calls, stops_at(k, false)))
                printf("%s at %u ms from %u: %d \"%s\"\n", names[k], at[i], since, got, calls), ++test_failures;
            CHECK_EQ(differs(false), NONE);
            none();
        }
        forget();
        s3_arena_t got = s3_arena_take(since + 1000, 32);
        if (got != S3_ARENA_REFUSED || strcmp(calls, AGAIN))
            printf("%s at 1000 ms from %u: %d \"%s\"\n", names[k], since, got, calls), ++test_failures;
        CHECK(!refused && !held);
        CHECK_EQ(differs(false), NONE);
        none();
        forget();
        s3_arena_give(); /* nothing is left to give */
        CHECK(!strcmp(calls, ""));

        /* The next take starts from the beginning, with its own clock. */
        all_free();
        forget();
        ready(since + 1001, 32);
        CHECK(!strcmp(calls, FIRST));
        give();
    }
}

/* An owner that was free and is busy again when asked once more. */
static void back(void)
{
    /* The tasks: asked at the first step, and again before READY. */
    all_free();
    script(TASKS, 1, 2);
    fill();
    forget();
    CHECK_EQ(s3_arena_take(0, 0), S3_ARENA_WAIT);
    CHECK(!strcmp(calls, "RHSPTDwAoT"));
    CHECK_EQ(differs(false), NONE);
    forget();
    ready(1, 0);
    CHECK(!strcmp(calls, "oTmcbw"));
    give();

    /* Wi-Fi likewise: closed at its step, and not when asked again. */
    all_free();
    script(WIFI, 1, 2);
    fill();
    forget();
    CHECK_EQ(s3_arena_take(0, 0), S3_ARENA_WAIT);
    CHECK(!strcmp(calls, FIRST));
    CHECK_EQ(differs(false), NONE);
    forget();
    ready(1, 0);
    CHECK(!strcmp(calls, "oTmcbw"));
    give();

    /* The same some passes later, while the page was in the way. */
    all_free();
    script(PAGE, 0, 2);
    script(TASKS, 1, 2);
    fill();
    CHECK_EQ(s3_arena_take(0, 0), S3_ARENA_WAIT);
    CHECK_EQ(s3_arena_take(1, 0), S3_ARENA_WAIT);
    CHECK_EQ(s3_arena_take(2, 0), S3_ARENA_WAIT);
    CHECK_EQ(differs(false), NONE);
    ready(3, 0);
    give();

    /* Every other owner is asked once everything before it is done, and is
     * found busy for two passes. The handles are not dropped a second time. */
    for (int k = PLAY; k <= STACK; ++k) {
        all_free();
        script(k, 0, 2);
        fill();
        forget();
        CHECK_EQ(s3_arena_take(0, 16), S3_ARENA_WAIT);
        CHECK_EQ(s3_arena_take(1, 16), S3_ARENA_WAIT);
        if (differs(false) != NONE)
            printf("%s: written before it let go\n", names[k]), ++test_failures;
        ready(2, 16);
        CHECK_EQ(strchr(calls, 'D') != NULL && strchr(calls, 'D') == strrchr(calls, 'D'), 1);
        give();
    }

    /* Back and staying: refused at the end, and never written. */
    for (int k = 0; k < PAGE; ++k) {
        all_free();
        script(k, k == TASKS || k == WIFI, INT_MAX);
        fill();
        CHECK_EQ(s3_arena_take(0, 16), S3_ARENA_WAIT);
        CHECK_EQ(s3_arena_take(1, 16), S3_ARENA_WAIT);
        CHECK_EQ(s3_arena_take(1000, 16), S3_ARENA_WAIT);
        CHECK_EQ(s3_arena_take(1001, 16), S3_ARENA_REFUSED);
        CHECK_EQ(differs(false), NONE);
        none();
    }
}

/* A give while the take still waits: everyone starts again, and the memory,
 * which may still have an owner, is left alone. */
static void given_up(void)
{
    for (int k = 0; k < OWNERS; ++k) {
        all_free();
        script(k, 0, INT_MAX);
        fill();
        CHECK_EQ(s3_arena_take(7000, 8), S3_ARENA_WAIT);
        forget();
        s3_arena_give();
        CHECK(!strcmp(calls, AGAIN));
        CHECK(!refused && !held);
        CHECK_EQ(differs(false), NONE);
        none();
        /* Much later, a take is new: its second has just begun. */
        forget();
        CHECK_EQ(s3_arena_take(90000, 16), S3_ARENA_WAIT);
        CHECK(!strcmp(calls, stops_at(k, true)));
        CHECK_EQ(s3_arena_take(90999, 16), S3_ARENA_WAIT);
        all_free();
        ready(90999, 16);
        give();
    }
}

static void rounds(void)
{
    uint32_t now = UINT32_MAX - 20000;
    static const size_t state[] = {0, 1, 16, 100, 8192};
    fill();
    for (int round = 0; round < 100; ++round) {
        all_free();
        int k = round % OWNERS, wait = round % 4;
        bool forever = round % 7 == 3;
        script(k, 0, forever ? INT_MAX : wait);
        size_t size = state[round % 5];
        s3_arena_t got;
        int passes = 0;
        while ((got = s3_arena_take(now, size)) == S3_ARENA_WAIT) {
            CHECK_EQ(differs(false), NONE);
            now += 90;
            ++passes;
        }
        if (forever) {
            CHECK_EQ(got, S3_ARENA_REFUSED);
            CHECK_EQ(passes, 13); /* 90 to 1080 ms wait, 1170 ms is too late */
            CHECK_EQ(differs(false), NONE);
            none();
        } else {
            CHECK_EQ(got, S3_ARENA_READY);
            CHECK_EQ(passes, wait);
            CHECK_EQ(differs(true), NONE);
            zeroed = true;
            handed_out(size);
            give();
        }
        CHECK(!refused && !held);
        now += 1234;
    }
}

#ifdef S3_BLE
static void bluetooth(void)
{
    all_free();
    fill();
    ble.busy = true;
    CHECK_EQ(s3_arena_take(0, 0), S3_ARENA_WAIT);
    CHECK_EQ(s3_arena_take(1, 0), S3_ARENA_WAIT);
    CHECK_EQ(s3_arena_take(1000, 0), S3_ARENA_WAIT);
    CHECK_EQ(s3_arena_take(1001, 0), S3_ARENA_REFUSED);
    ble.busy = false;
    ready(1001, 0);
    CHECK(ble.closed);
    give();
    CHECK(!ble.closed);
}
#endif

int main(void)
{
    at_once();
    sizes();
    other_size();
    after();
    never(5000, 0);
    never(5000, 1);
    never(5000, 1500); /* the copy of a large package */
    never(0, 3000);
    never(UINT32_MAX - 500, 0); /* the clock wraps in the middle */
    never(UINT32_MAX - 999, 90); /* and as the second ends */
    never(UINT32_MAX, 0);
    back();
    given_up();
    rounds();
#ifdef S3_BLE
    bluetooth();
#endif
    TEST_END();
}
