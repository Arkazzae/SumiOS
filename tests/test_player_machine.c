/* The player's state machine, driven by a pretend source and a clock. */
#include "player/machine.h"
#include "test.h"

#define S(x) ((int64_t)(x) * 1000000)

static player_t p;
static int64_t now;
static bool open_; /* What the caller holds, from the bits alone. */
static int opens, seeks;
static int64_t last_open = -S(100);
static bool moved; /* A redirect opens the new address at once. */

static unsigned carry(unsigned todo)
{
    if (todo & PLAYER_DO_CLOSE) {
        CHECK(open_);
        open_ = false;
    }
    if (todo & PLAYER_DO_OPEN) {
        CHECK(!open_);
        open_ = true;
        opens++;
        if (p.live >> p.track & 1) {
            CHECK(moved || now - last_open >= PLAYER_GAP_US);
            last_open = now;
        }
    }
    if (todo & PLAYER_DO_SEEK) {
        CHECK(open_);
        seeks++;
    }
    CHECK_EQ(open_, p.open);
    return todo;
}

static unsigned event(player_event_t e, int32_t value)
{
    moved = e == PLAYER_MOVED;
    unsigned todo = carry(player_event(&p, e, value, now));
    moved = false;
    return todo;
}

/* Lets time pass and sends TICK whenever one is due. */
static void wait_us(int64_t us)
{
    int64_t end = now + us;
    while (p.due <= end) {
        now = p.due > now ? p.due : now;
        event(PLAYER_TICK, 0);
    }
    now = end;
}

static void start(int count, uint32_t live, int first)
{
    p = (player_t){0};
    open_ = false;
    opens = seeks = 0;
    now += S(10);
    carry(player_start(&p, count, live, first, now));
}

static void test_stream(void)
{
    start(3, 7, 1);
    CHECK_EQ(p.state, OS_STARTING);
    CHECK_EQ(opens, 1);
    CHECK_EQ(p.track, 1);
    event(PLAYER_BUFFERED, 0);
    CHECK_EQ(p.state, OS_PLAYING);
    CHECK(player_sounds(&p));
    CHECK_EQ(p.due, INT64_MAX);

    /* Lost again and again: 2, 4, 8, 16, 32, 64, 64 ... seconds, then broken. */
    static const int waits[PLAYER_TRIES] = {2, 4, 8, 16, 32, 64, 64, 64, 64, 64};
    for (int i = 0; i < PLAYER_TRIES; i++) {
        event(PLAYER_LOST, 0);
        CHECK_EQ(p.state, OS_WAITING);
        CHECK_EQ(p.why, OS_PLAY_NO_NETWORK);
        CHECK_EQ(p.due - now, S(waits[i]));
        int before = opens;
        wait_us(S(waits[i]) - 1);
        CHECK_EQ(opens, before);
        wait_us(1);
        CHECK_EQ(opens, before + 1);
        CHECK_EQ(p.state, OS_STARTING);
    }
    event(PLAYER_LOST, 0);
    CHECK_EQ(p.state, OS_BROKEN);
    CHECK_EQ(p.why, OS_PLAY_NO_NETWORK);
    CHECK(!p.open);
    event(PLAYER_RESUME, 0);
    CHECK_EQ(p.state, OS_STARTING);
    CHECK(!p.open); /* Not sooner than PLAYER_GAP_US after the last try. */
    wait_us(PLAYER_GAP_US);
    CHECK(p.open);
}

/* A server that accepts and drops at once is never asked faster; a long good connection resets. */
static void test_polite(void)
{
    start(1, 1, 0);
    for (int i = 0; i < 4; i++) {
        event(PLAYER_BUFFERED, 0);
        wait_us(S(1));
        event(PLAYER_ENDED, 0);
        CHECK_EQ(p.due - now, S(2) << i);
        wait_us(p.due - now);
    }
    event(PLAYER_BUFFERED, 0);
    wait_us(PLAYER_STEADY_US);
    event(PLAYER_LOST, 0);
    CHECK_EQ(p.due - now, S(2));

    /* Connecting takes too long. */
    wait_us(S(2));
    CHECK(p.open);
    wait_us(PLAYER_START_US);
    CHECK_EQ(p.state, OS_WAITING);
    CHECK_EQ(p.due - now, S(4));
}

static void test_pause(void)
{
    start(2, 1, 0);
    event(PLAYER_BUFFERED, 0);
    event(PLAYER_PAUSE, 0);
    CHECK_EQ(p.state, OS_PAUSED);
    CHECK(!player_sounds(&p));
    event(PLAYER_RESUME, 0);
    CHECK_EQ(p.state, OS_PLAYING);
    CHECK_EQ(opens, 1);

    /* A stream paused for long is dropped, and starts again at the live point. */
    event(PLAYER_PAUSE, 0);
    wait_us(PLAYER_HOLD_US);
    CHECK(!p.open);
    CHECK_EQ(p.state, OS_PAUSED);
    wait_us(S(3600));
    event(PLAYER_RESUME, 0);
    CHECK_EQ(opens, 2);
    CHECK_EQ(p.state, OS_STARTING);

    /* A paused stream that is lost waits for resume, not for the network. */
    event(PLAYER_PAUSE, 0);
    event(PLAYER_BUFFERED, 0);
    event(PLAYER_LOST, 0);
    CHECK_EQ(p.state, OS_PAUSED);
    CHECK_EQ(p.due, INT64_MAX);
    CHECK(!p.open);

    /* A file keeps its place for as long as it likes. */
    start(2, 0, 1);
    event(PLAYER_BUFFERED, 0);
    event(PLAYER_PAUSE, 0);
    wait_us(S(3600));
    CHECK(p.open);
    event(PLAYER_SEEK, 90);
    CHECK_EQ(seeks, 1);
    CHECK_EQ(p.seek, 90);
    CHECK_EQ(p.state, OS_PAUSED);
    event(PLAYER_RESUME, 0);
    CHECK_EQ(p.state, OS_STARTING);
    event(PLAYER_BUFFERED, 0);
    CHECK_EQ(p.state, OS_PLAYING);
    CHECK_EQ(opens, 1);

    /* Pausing while waiting for the network stops the waiting. */
    start(1, 1, 0);
    event(PLAYER_LOST, 0);
    event(PLAYER_PAUSE, 0);
    CHECK_EQ(p.due, INT64_MAX);
    wait_us(S(600));
    CHECK_EQ(opens, 1);
    event(PLAYER_PAUSE, 0);
    CHECK_EQ(p.state, OS_PAUSED);
}

static void test_step(void)
{
    start(4, 15, 0);
    event(PLAYER_BUFFERED, 0);
    for (int i = 0; i < 6; i++) {
        event(PLAYER_STEP, 1);
        wait_us(S(1) / 10);
    }
    CHECK_EQ(p.track, 2);
    wait_us(PLAYER_SETTLE_US);
    CHECK_EQ(opens, 1); /* Only the first: steps settle, and a second after the last one. */
    wait_us(S(1) / 10);
    CHECK_EQ(opens, 2);
    event(PLAYER_STEP, 1);
    wait_us(PLAYER_SETTLE_US);
    CHECK_EQ(opens, 2); /* The last connection was too recent. */
    wait_us(PLAYER_GAP_US - PLAYER_SETTLE_US);
    CHECK_EQ(opens, 3);
    event(PLAYER_STEP, -4);
    CHECK_EQ(p.track, 3);
    event(PLAYER_STEP, -9);
    CHECK_EQ(p.track, 2);
    event(PLAYER_STEP, 4 * 1000 + 1);
    CHECK_EQ(p.track, 3);
    wait_us(S(1));
    CHECK_EQ(opens, 4);

    /* Seeking a stream means nothing. */
    event(PLAYER_SEEK, 10);
    CHECK_EQ(seeks, 0);
    event(PLAYER_STOP, 0);
    CHECK_EQ(p.state, OS_SILENT);
    CHECK(!p.open);
}

static void test_files(void)
{
    start(3, 0, 0);
    event(PLAYER_BUFFERED, 0);
    event(PLAYER_SEEK, 30);
    CHECK_EQ(p.state, OS_STARTING);
    event(PLAYER_BUFFERED, 0);
    event(PLAYER_ENDED, 0);
    CHECK_EQ(p.track, 1);
    CHECK_EQ(p.seek, 0);
    CHECK_EQ(opens, 2); /* At once: no wait between files. */
    event(PLAYER_NOT_MP3, 0);
    CHECK_EQ(p.track, 2);
    event(PLAYER_BUFFERED, 0);
    event(PLAYER_ENDED, 0);
    CHECK_EQ(p.state, OS_SILENT);
    CHECK_EQ(p.track, 2);
    CHECK(!p.open);
    event(PLAYER_RESUME, 0);
    CHECK_EQ(p.state, OS_STARTING);

    /* Every file broken: give up instead of going around for ever. */
    start(3, 0, 1);
    event(PLAYER_REFUSED, 0);
    event(PLAYER_LOST, 0);
    CHECK_EQ(p.state, OS_STARTING);
    event(PLAYER_NOT_MP3, 0);
    CHECK_EQ(p.state, OS_BROKEN);
    CHECK_EQ(p.why, OS_PLAY_NOT_MP3);
    CHECK_EQ(opens, 3);

    /* A file of zeros fills the buffer before the decoder finds no frame in it. That is no file
     * that played: a list of nothing else gives up, with the reason of the last one tried. */
    start(2, 0, 0);
    event(PLAYER_REFUSED, 0);
    event(PLAYER_BUFFERED, 0);
    event(PLAYER_NOT_MP3, 0);
    CHECK_EQ(p.state, OS_BROKEN);
    CHECK_EQ(p.why, OS_PLAY_NOT_MP3);
    start(2, 0, 0);
    for (int i = 0; i < 4 && p.state != OS_BROKEN; i++) {
        event(PLAYER_BUFFERED, 0);
        event(PLAYER_NOT_MP3, 0);
    }
    CHECK_EQ(p.state, OS_BROKEN);
    CHECK_EQ(opens, 2);

    /* A broken last file ends the list like a good one, instead of starting it again. */
    start(2, 0, 0);
    event(PLAYER_BUFFERED, 0);
    event(PLAYER_ENDED, 0);
    event(PLAYER_BUFFERED, 0);
    event(PLAYER_NOT_MP3, 0);
    CHECK_EQ(p.state, OS_SILENT);
    CHECK_EQ(p.track, 1);
    CHECK(!p.open);
    CHECK_EQ(opens, 2);
}

static void test_refusals(void)
{
    start(2, 3, 0);
    event(PLAYER_REFUSED, 0);
    CHECK_EQ(p.state, OS_BROKEN);
    CHECK_EQ(p.why, OS_PLAY_REFUSED);
    event(PLAYER_BUFFERED, 0); /* Late news from the closed source changes nothing. */
    CHECK_EQ(p.state, OS_BROKEN);

    start(2, 3, 0);
    for (int i = 0; i < PLAYER_MOVES; i++)
        CHECK_EQ(event(PLAYER_MOVED, 0), PLAYER_DO_CLOSE | PLAYER_DO_OPEN);
    event(PLAYER_MOVED, 0);
    CHECK_EQ(p.state, OS_BROKEN);

    start(2, 3, 1);
    event(PLAYER_NO_MEMORY, 0);
    CHECK_EQ(p.why, OS_PLAY_NO_MEMORY);
    start(2, 3, 2);
    CHECK_EQ(p.state, OS_BROKEN);
    start(0, 0, 0);
    CHECK_EQ(p.state, OS_BROKEN);
    event(PLAYER_STEP, 1);
    CHECK_EQ(opens, 0);
}

/* Anything in any order: the bits stay consistent and no stream is opened twice within
 * PLAYER_GAP_US, which carry() checks. */
static void test_random(void)
{
    uint32_t seed = 12345;
    for (int run = 0; run < 200; run++) {
        seed = seed * 1103515245 + 12345;
        start(1 + (int)(seed >> 16) % OS_TRACKS_MAX, seed, 0);
        for (int i = 0; i < 2000; i++) {
            seed = seed * 1103515245 + 12345;
            unsigned r = seed >> 8;
            if (r % 3 == 0)
                wait_us((int64_t)(r >> 4 & 0xffff) * 100);
            event((player_event_t)(r % (PLAYER_NO_MEMORY + 1)), (int32_t)(r >> 12) - 1000);
            CHECK(p.state <= OS_BROKEN && p.track < p.count);
            CHECK(p.due > now || p.due == INT64_MAX ||
                  (p.state != OS_WAITING && p.state != OS_STARTING));
        }
    }
}

int main(void)
{
    test_stream();
    test_polite();
    test_pause();
    test_step();
    test_files();
    test_refusals();
    test_random();
    TEST_END();
}
