/* The hang guard with a watchdog and a CCOUNT of this test's, on the real
 * scheduler, then the record that a hang or a fault leaves, and the time
 * played. The chip's part, vectors and registers, needs a device. */
#include "test.h"
#include "nor.h"
#include "../guard.h"
#include "../boot/loader/trial.h"
#include "../card/sd.h"
#include "../played.h"
#include "../scheduler.h"
#include "../store.h"
#include <setjmp.h>
#include <string.h>

enum { TASKS = 3, BUILD = 0x1a2b3c4d };
static const char VERSION[32] = "0.1.0-alpha.6";

/* 64 bits of cycles, of which the chip shows 32. */
static uint64_t cycle;
static unsigned per_ms, feeds;
static uint32_t idle_ms; /* Since the watchdog was fed. */
static bool armed;
volatile uint32_t s3_stops; /* The loader's count. */
static jmp_buf reset;

uint32_t s3_guard_cycles(void)
{
    return (uint32_t)cycle;
}

uint32_t s3_guard_per_ms(void)
{
    return per_ms;
}

void s3_watchdog_progress(void)
{
    idle_ms = 0;
    ++feeds;
}

/* Work that takes time and never sleeps. */
static void busy(uint32_t ms)
{
    while (ms--) {
        cycle += per_ms;
        if (armed && ++idle_ms >= S3_GUARD_LIMIT) {
            s3_fault_record(S3_CRASH_HANG, 0x42123456, 0x82001234, 0, 0);
            longjmp(reset, 1);
        }
    }
}

bool __real_blocks_read(uint32_t lba, uint8_t bytes[SD_BYTES]);
bool __real_blocks_read(uint32_t lba, uint8_t bytes[SD_BYTES])
{
    (void)bytes;
    busy(2);
    return lba != 0;
}
bool __real_blocks_write(uint32_t lba, const uint8_t bytes[SD_BYTES]);
bool __real_blocks_write(uint32_t lba, const uint8_t bytes[SD_BYTES])
{
    (void)bytes;
    busy(4);
    return lba != 0;
}
bool __real_blocks_write_run(uint32_t lba, const uint8_t *bytes, unsigned count);
bool __real_blocks_write_run(uint32_t lba, const uint8_t *bytes, unsigned count)
{
    (void)bytes;
    (void)count;
    busy(1000 + SD_RUN * 250); /* No run lasts longer (sd.c). */
    return lba != 0;
}
bool __wrap_blocks_read(uint32_t lba, uint8_t bytes[SD_BYTES]);
bool __wrap_blocks_write(uint32_t lba, const uint8_t bytes[SD_BYTES]);
bool __wrap_blocks_write_run(uint32_t lba, const uint8_t *bytes, unsigned count);

static void quick(void *context, uint32_t now)
{
    (void)context;
    (void)now;
    busy(1);
}

static void forever(void *context, uint32_t now)
{
    (void)context;
    (void)now;
    for (;;)
        busy(1);
}

/* A flash erase is short, but a store commit, a public key and the
 * drawing after them may fall into one pass. */
static void slow(void *context, uint32_t now)
{
    (void)now;
    busy(*(uint32_t *)context);
}

static void copy(void *context, uint32_t now)
{
    (void)now;
    uint8_t sector[SD_BYTES] = {0};
    for (uint32_t i = *(uint32_t *)context; i; --i) {
        __wrap_blocks_read(i, sector);
        __wrap_blocks_write(i, sector);
    }
}

/* On the slowest card that still passes as a good one. */
static void copy_runs(void *context, uint32_t now)
{
    (void)now;
    for (uint32_t i = *(uint32_t *)context; i; --i)
        __wrap_blocks_write_run(i, NULL, SD_RUN);
}

/* The runtime's loop: a pass, then the word to the guard. */
static uint32_t run(void (*task)(void *, uint32_t), uint32_t argument, uint32_t ms)
{
    s3_task_t tasks[TASKS] = {{.run = quick}, {.run = quick}, {.run = task}};
    for (unsigned i = 0; i < TASKS; ++i)
        s3_arm(&tasks[i], 0, 0, i == 2 ? 500 : 4);
    s3_clock_t clock = {.boundary = (uint32_t)cycle};
    idle_ms = 0;
    s3_guard_passed(&S3_KEPT->run, (uint32_t)cycle, 0);
    while (clock.ms < ms) {
        uint32_t now = s3_clock_update(&clock, (uint32_t)cycle, per_ms);
        if (s3_wait(tasks, TASKS, now)) {
            busy(1);
            continue;
        }
        s3_run(tasks, TASKS, &argument, now);
        s3_guard_pass(now);
    }
    return clock.ms;
}

static void begin(void)
{
    memset(S3_KEPT, 0, sizeof *S3_KEPT);
    s3_crash_boot(1, BUILD, VERSION);
    s3_crash_app("snake", "1.2.0");
    S3_KEPT->run.guarded = armed = true;
}

static bool trips(void (*task)(void *, uint32_t), uint32_t argument, uint32_t ms)
{
    begin();
    if (setjmp(reset))
        return true;
    run(task, argument, ms);
    return false;
}

static void guard(void)
{
    static const unsigned clocks[] = {40000, 80000, 240000};
    for (unsigned i = 0; i < 3; ++i) {
        per_ms = clocks[i];
        cycle = UINT32_MAX - 1000; /* The counter wraps at once. */
        CHECK(!trips(quick, 0, 60000));
        /* The app or service that never returns. */
        uint64_t start = cycle;
        s3_crash_t c;
        CHECK(trips(forever, 0, 60000));
        uint64_t took = (cycle - start) / per_ms;
        CHECK(took >= S3_GUARD_LIMIT && took < S3_GUARD_LIMIT + 10);
        s3_crash_boot(3, BUILD, VERSION);
        CHECK(s3_crash_take(&c));
        CHECK_EQ(c.kind, S3_CRASH_HANG);
        CHECK_EQ(c.task, 3);
        CHECK(!strcmp(c.app, "snake"));
        /* What takes long and says nothing: a TLS client's key on the
         * slowest clock, with every bank of the store before it. */
        CHECK(!trips(slow, 5000 + 15 * 400, 60000));
        /* What takes longer and reports: 90 s of the card in one pass. */
        CHECK(!trips(copy, 15000, 200000));
        CHECK(!trips(copy_runs, 10, 200000));
        /* Reading for ever is a hang too. */
        start = cycle;
        CHECK(trips(copy, 1000000, 1000000));
        took = (cycle - start) / per_ms;
        CHECK(took >= S3_GUARD_WORK + S3_GUARD_LIMIT - 100 &&
              took <= S3_GUARD_WORK + S3_GUARD_LIMIT + 100);
    }
    /* Many passes of work do not add up: vault keys, a USB transfer. */
    CHECK(!trips(slow, 400, 400000));
    /* The loader's count of stops holds for the first minute, then ends. */
    s3_stops = s3_stops_word(2);
    CHECK(!trips(slow, 100, S3_STOPS_AGE - 1000));
    CHECK_EQ(s3_stops, s3_stops_word(2));
    CHECK(!trips(slow, 100, S3_STOPS_AGE + 1000));
    CHECK_EQ(s3_stops, s3_stops_word(0));
    /* A start on trial is the loader's to watch. Nothing here feeds it. */
    s3_stops = s3_stops_word(1);
    begin();
    S3_KEPT->run.guarded = armed = false;
    feeds = 0;
    run(copy, 10, S3_STOPS_AGE + 1000);
    CHECK_EQ(feeds, 0);
    CHECK_EQ(s3_stops, s3_stops_word(1));
    /* And a confirmed one that hangs is no failed trial. */
    s3_trial_t trial = {0};
    image_t image = {.digest = {1, 2, 3}};
    s3_mark_trial(&trial, &image);
    CHECK(s3_unconfirmed(&trial, 7, &image));
    trial.pending = 0; /* s3_confirm_boot, the only place that changes it. */
    CHECK(!s3_unconfirmed(&trial, 3, &image) && !s3_unconfirmed(&trial, 7, &image));
}

static void fault(void)
{
    memset(S3_KEPT, 0xa5, sizeof *S3_KEPT);
    s3_crash_boot(1, BUILD, VERSION);
    s3_crash_app("a-long-name-of-an-app", "1.0.0");
    s3_guard_passed(&S3_KEPT->run, 0, 123456);
    s3_fault_record(S3_CRASH_FAULT, 0x43001234, 0x8037abcd, 28, 0x10);
}

static void record(void)
{
    s3_crash_t c;
    /* Rubbish after the power was off, and a start without an error. */
    memset(S3_KEPT, 0xa5, sizeof *S3_KEPT);
    s3_crash_boot(1, BUILD, VERSION);
    CHECK(!s3_crash_take(&c));
    s3_crash_boot(3, BUILD, VERSION);
    CHECK(!s3_crash_take(&c));

    /* Written, read once. */
    fault();
    s3_crash_boot(3, BUILD, VERSION);
    CHECK(s3_crash_take(&c));
    CHECK_EQ(c.kind, S3_CRASH_FAULT);
    CHECK_EQ(c.cause, 28);
    CHECK_EQ(c.pc, 0x43001234);
    CHECK_EQ(c.caller, 0x4037abcd);
    CHECK_EQ(c.address, 0x10);
    CHECK_EQ(c.seconds, 123);
    CHECK(!strcmp(c.app, "a-long-name-of-") && !strcmp(c.app_version, "1.0.0"));
    CHECK(!strcmp(c.version, VERSION));
    CHECK(!s3_crash_take(&c));
    s3_crash_boot(3, BUILD, VERSION);
    CHECK(!s3_crash_take(&c));

    /* The second stage fired after the record was whole. */
    fault();
    s3_crash_boot(7, BUILD, VERSION);
    CHECK(s3_crash_take(&c) && c.kind == S3_CRASH_FAULT);

    /* Nobody could write one: the cause of the reset, the app and the
     * time are known all the same. */
    s3_crash_boot(1, BUILD, VERSION);
    s3_crash_app("mail", "1.0.0");
    s3_guard_passed(&S3_KEPT->run, 0, 7999);
    s3_crash_boot(7, BUILD, VERSION);
    CHECK(s3_crash_take(&c));
    CHECK(c.kind == S3_CRASH_HANG && !c.pc && c.seconds == 7 && !strcmp(c.app, "mail"));
    /* But not from a run of another build, or after a wanted restart. */
    s3_crash_app("mail", "1.0.0");
    s3_crash_boot(7, BUILD + 1, VERSION);
    CHECK(!s3_crash_take(&c));
    s3_crash_app("mail", "1.0.0");
    s3_crash_boot(3, BUILD + 1, VERSION);
    CHECK(!s3_crash_take(&c));

    /* Another build, another version, no power. */
    fault();
    s3_crash_boot(3, BUILD + 1, VERSION);
    CHECK(!s3_crash_take(&c));
    fault();
    s3_crash_boot(3, BUILD, (char[32]){"0.1.0-alpha.7"});
    CHECK(!s3_crash_take(&c));
    fault();
    s3_crash_boot(15, BUILD, VERSION);
    CHECK(!s3_crash_take(&c));

    /* One bit anywhere. */
    fault();
    s3_kept_t good = *S3_KEPT;
    for (unsigned bit = 0; bit < 8 * sizeof(s3_crash_t); ++bit) {
        *S3_KEPT = good;
        ((uint8_t *)&S3_KEPT->crash)[bit / 8] ^= 1 << bit % 8;
        s3_crash_boot(3, BUILD, VERSION);
        CHECK(!s3_crash_take(&c));
    }
    *S3_KEPT = good;
    s3_crash_boot(3, BUILD, VERSION);
    CHECK(s3_crash_take(&c));
}

/* A smashed stack may leave a piece of a password where an address was. */
static void secrets(void)
{
    static const struct { uint32_t in; bool code, data; } at[] = {
        {0x73736170, false, false}, /* "pass" */
        {0x30313233, false, false}, {0x41414141, false, false}, {0x7f7f7f7f, false, false},
        {0x42123456, true, false}, {0x43000040, true, false}, {0x40381234, true, false},
        {0x40374000, true, false}, {0x40377ffc, true, false}, /* SRAM0 */
        {0x3fca1234, false, true}, {0x3d000100, false, true}, {0x60038000, false, true},
        {0x50000100, false, true}, {4, false, true},
    };
    for (unsigned i = 0; i < sizeof at / sizeof *at; ++i) {
        s3_crash_t c;
        memset(S3_KEPT, 0, sizeof *S3_KEPT);
        s3_crash_boot(1, BUILD, VERSION);
        s3_fault_record(S3_CRASH_FAULT, at[i].in, at[i].in, 28, at[i].in);
        s3_crash_boot(3, BUILD, VERSION);
        CHECK(s3_crash_take(&c));
        CHECK_EQ(c.pc, at[i].code ? at[i].in : 0);
        CHECK_EQ(c.address, at[i].code || at[i].data ? at[i].in : 0);
        /* Two bits of a return address belong to the window. */
        CHECK(c.caller == 0 || c.caller >> 30 == 1);
    }
}

static _Alignas(4) uint8_t scratch[S3_STORE_SCRATCH];

/* The deepest use, from the words below the first frame. */
static void depth(void)
{
    enum { WORDS = S3_STACK_BYTES / 4, FRAME = WORDS - 100 };
    static uint32_t words[WORDS + 2];
    CHECK_EQ(S3_STACK_BYTES, 12288);
    memset(words, 0xa5, sizeof words);
    uint32_t *low = words + 1, *top = low + WORDS;
    s3_stack_fill(low, low + FRAME);
    CHECK_EQ(words[0], 0xa5a5a5a5); /* Not into the guard below, */
    CHECK_EQ(low[FRAME], 0xa5a5a5a5); /* nor into the running frame. */
    CHECK_EQ(low[0], S3_STACK_PATTERN);
    CHECK_EQ(low[FRAME - 1], S3_STACK_PATTERN);
    CHECK_EQ(s3_stack_depth(low, top), 4 * 100);
    low[FRAME - 1] = 0;
    CHECK_EQ(s3_stack_depth(low, top), 4 * 101);
    /* A frame may leave words untouched above its deepest store. */
    low[500] = 0;
    CHECK_EQ(s3_stack_depth(low, top), 4 * (WORDS - 500));
    low[0] = 0;
    CHECK_EQ(s3_stack_depth(low, top), S3_STACK_BYTES);
    s3_stack_fill(low, top);
    CHECK_EQ(s3_stack_depth(low, top), 0);
}

/* The debug vector's report of a BREAK and of the stack's watchpoint. */
static void stack(void)
{
    /* The numbers are kept in flash and read by other builds. */
    CHECK_EQ(S3_CRASH_BREAK, 4);
    CHECK_EQ(S3_CRASH_STOP, 5);
    CHECK_EQ(S3_CRASH_STACK, 6);
    CHECK_EQ(s3_fault_kind(S3_CRASH_BREAK, 0x04), S3_CRASH_STACK);
    CHECK_EQ(s3_fault_kind(S3_CRASH_BREAK, 0x04 | 0x20), S3_CRASH_STACK);
    /* BREAK, BREAK.N, ICOUNT, IBREAK and a debugger's interrupt. */
    static const uint32_t other[] = {0, 0x01, 0x02, 0x08, 0x10, 0x20};
    for (unsigned i = 0; i < sizeof other / sizeof *other; ++i)
        CHECK_EQ(s3_fault_kind(S3_CRASH_BREAK, other[i]), S3_CRASH_BREAK);
    /* For every other kind the cause means something else. */
    static const unsigned kinds[] = {S3_CRASH_HANG, S3_CRASH_FAULT, S3_CRASH_DOUBLE, S3_CRASH_STOP};
    for (unsigned i = 0; i < sizeof kinds / sizeof *kinds; ++i)
        CHECK_EQ(s3_fault_kind(kinds[i], 0x04), kinds[i]);

    /* Kept, read back and put into words. */
    memset(disk, 0xff, sizeof disk);
    reset_io();
    CHECK(s3_store_mount(scratch, sizeof scratch));
    s3_crash_t c, last;
    memset(S3_KEPT, 0, sizeof *S3_KEPT);
    s3_crash_boot(1, BUILD, VERSION);
    s3_fault_record(s3_fault_kind(S3_CRASH_BREAK, 0x04), 0x40381234, 0x8037abcd, 0x04, 0);
    s3_crash_boot(3, BUILD, VERSION);
    CHECK(s3_crash_take(&c));
    CHECK_EQ(c.kind, S3_CRASH_STACK);
    s3_crash_keep(&c);
    CHECK(s3_crash_last(&last) && last.kind == S3_CRASH_STACK);
    char text[S3_CRASH_TEXT];
    s3_crash_text(&last, text);
    CHECK(!strncmp(text, "system\nstack 4  task 0", 22));

    /* A kind this build does not know, as an older one sees "stack": the
     * record is dropped, in RTC memory and in the kept copy. */
    memset(S3_KEPT, 0, sizeof *S3_KEPT);
    s3_crash_boot(1, BUILD, VERSION);
    s3_fault_record(S3_CRASH_KINDS, 0x40381234, 0, 0, 0);
    s3_crash_keep(&S3_KEPT->crash);
    CHECK(!s3_crash_last(&last));
    s3_crash_boot(3, BUILD, VERSION);
    CHECK(!s3_crash_take(&c));
    /* The same record of a known kind is taken. */
    s3_fault_record(S3_CRASH_KINDS - 1, 0x40381234, 0, 0, 0);
    s3_crash_keep(&S3_KEPT->crash);
    CHECK(s3_crash_last(&last));
    CHECK(s3_store_erase());
}

static void kept(void)
{
    memset(disk, 0xff, sizeof disk);
    reset_io();
    CHECK(s3_store_mount(scratch, sizeof scratch));
    s3_crash_t c, last;
    CHECK(!s3_crash_last(&last));
    fault();
    s3_crash_boot(3, BUILD, VERSION);
    CHECK(s3_crash_take(&c));
    s3_crash_keep(&c);
    CHECK(s3_store_flush() && s3_store_mount(scratch, sizeof scratch));
    CHECK(s3_crash_last(&last) && !memcmp(&c, &last, sizeof c));

    char text[S3_CRASH_TEXT];
    s3_crash_text(&last, text);
    CHECK(!strcmp(text, "a-long-name-of- 1.0.0\n"
                        "fault 28  task 0  123 s\n"
                        "pc 43001234 from 4037abcd\n"
                        "at 00000010 build 1a2b3c4d\n"
                        "0.1.0-alpha.6\n"));
    /* The longest of everything fits, and each line the screen. */
    memset(last.app, 'w', 15);
    memset(last.app_version, 'w', 15);
    memset(last.version, 'w', 31);
    last.kind = S3_CRASH_DOUBLE;
    last.cause = last.task = 255;
    last.seconds = UINT32_MAX;
    s3_crash_text(&last, text);
    CHECK(strlen(text) < sizeof text);

    last.version[31] = 'w'; /* Not ended. */
    s3_crash_keep(&last);
    CHECK(!s3_crash_last(&last));
    s3_crash_keep(&c);
    CHECK(s3_crash_last(&last));
    CHECK(s3_store_erase());
    CHECK(!s3_crash_last(&last));
}

static void played(void)
{
    enum { S = 1000000 };
    s3_played_t p = {0};
    CHECK_EQ(s3_played_seconds("snake"), 0);
    s3_played_step(&p, "", 5 * S, 0);
    s3_played_step(&p, "snake", 10 * S, 2 * S);
    CHECK_EQ(s3_storage(), S3_FLASH);
    s3_played_step(&p, "snake", 60 * S, 2 * S); /* Nothing is written while it runs. */
    CHECK_EQ(s3_storage(), S3_FLASH);
    s3_played_step(&p, "", 100 * S, 32 * S); /* 90 s, 30 of them dark. */
    CHECK_EQ(s3_played_seconds("snake"), 60);
    CHECK_EQ(s3_storage(), S3_PENDING);
    CHECK_EQ(s3_played_seconds("fishing"), 0);
    s3_played_step(&p, "snake", 200 * S, 32 * S);
    s3_played_step(&p, "fishing", 201 * S + S / 2, 32 * S); /* Rounded. */
    CHECK_EQ(s3_played_seconds("snake"), 62);
    s3_played_step(&p, "", 201 * S + S / 2 + 499999, 32 * S); /* Too short to count. */
    CHECK_EQ(s3_played_seconds("fishing"), 0);
    CHECK(!s3_app_load(S3_PLAYED_ID, "fishing", NULL, 0));
    uint32_t most = UINT32_MAX - 3;
    CHECK(s3_app_save(S3_PLAYED_ID, "snake", &most, sizeof most));
    s3_played_step(&p, "snake", 300 * S, 32 * S);
    s3_played_step(&p, "", 310 * S, 32 * S);
    CHECK_EQ(s3_played_seconds("snake"), UINT32_MAX);
    CHECK(s3_store_flush() && s3_store_mount(scratch, sizeof scratch));
    CHECK_EQ(s3_played_seconds("snake"), UINT32_MAX);
    CHECK(s3_store_erase());
    CHECK_EQ(s3_played_seconds("snake"), 0);
}

int main(void)
{
    guard();
    record();
    secrets();
    kept();
    stack();
    depth();
    played();
    TEST_END();
}
