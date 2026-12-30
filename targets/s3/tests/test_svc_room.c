/* The service room (svc/room.c) and the task slots (svc/tasks.c) on host
 * fibers, with the board's sizes: one connection, two task stacks. The
 * TLS client and the transport are stand-ins that record what the room
 * asks of them. Time is virtual. */
#include <string.h>
#include "test.h"
#include "../svc/room.h"
#include "../svc/tasks.h"
#include "../svc/transport.h"
#include "freertos/task.h"

_Static_assert(SVC_CONNECTIONS == 1 && SVC_TASKS == 2 && SVC_ROOM_STACKS == 1 &&
                   SVC_TASK_STACK == 10240,
               "the test expects the board's room");

/* The app page. An open app owns the bottom, the room may borrow the rest. */
static _Alignas(16) uint8_t page[65536];

static void app_open(size_t memory)
{
    CHECK(svc_room_recall());
    svc_room_lend(page + memory, sizeof page - memory);
}

#define REQUIRE_CONN(c)                          \
    do {                                         \
        CHECK(c);                                \
        if (!(c))                                \
            exit(EXIT_FAILURE);                  \
    } while (0)

static bool in_page(const void *p, size_t size)
{
    const uint8_t *b = p;
    return b >= page && b + size <= page + sizeof page;
}

/* ---- Stand-ins -------------------------------------------------------- */

static unsigned closed_tcp, closed_conn, cleared_tls;
static int last_closed = -1;

void svc_conn_close(svc_conn_t *c)
{
    ++closed_conn;
    c->tcp = -1;
}

void tls_clear(tls_client_t *t)
{
    (void)t;
    ++cleared_tls;
}

void svc_tcp_close(int handle)
{
    ++closed_tcp;
    last_closed = handle;
}

static const void *forgotten;
static size_t forgotten_size;
static unsigned forgets;

void svc_sockets_forget(const void *memory, size_t size)
{
    forgotten = memory;
    forgotten_size = size;
    ++forgets;
}

/* ---- Fibers ------------------------------------------------------------ */

enum { FIBERS = SVC_ROOM_QUEUE + 2 };
static uint8_t stacks[FIBERS][2048];
static s3_fiber_t fibers[FIBERS];
static uint32_t now = 1000;

typedef struct {
    svc_conn_t *got;
    bool tried, release, again;
    unsigned order;
} job_t;

static job_t jobs[FIBERS];
static unsigned served;

static bool released(void *arg)
{
    return ((job_t *)arg)->release;
}

/* Take a connection, note the order it came in, hold it until told. */
static int holder(void *arg)
{
    job_t *j = arg;
    j->tried = true;
    j->got = svc_conn_take();
    if (!j->got)
        return -1;
    j->order = ++served;
    if (j->again && svc_conn_take())
        return -2;
    s3_fiber_park(released, j, S3_FIBER_FOREVER);
    svc_conn_give(j->got);
    j->got = NULL;
    return 0;
}

static void step_all(void)
{
    for (unsigned i = 0; i < FIBERS; ++i)
        s3_fiber_step(&fibers[i], now);
}

static void advance(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 50) {
        now += 50;
        step_all();
    }
}

static void begin(unsigned i)
{
    jobs[i] = (job_t){0};
    CHECK(s3_fiber_start(&fibers[i], stacks[i], sizeof stacks[i], holder, &jobs[i]));
    s3_fiber_step(&fibers[i], now);
}

static void finish(void)
{
    for (unsigned i = 0; i < FIBERS; ++i) {
        jobs[i].release = true;
        if (fibers[i].state == S3_FIBER_PARKED || fibers[i].state == S3_FIBER_READY)
            s3_fiber_cancel(&fibers[i]);
    }
    for (unsigned k = 0; k < 4; ++k)
        step_all();
    for (unsigned i = 0; i < FIBERS; ++i)
        CHECK(fibers[i].state != S3_FIBER_PARKED && fibers[i].state != S3_FIBER_READY);
    CHECK_EQ(svc_room_stats().used, 0);
    CHECK_EQ(svc_room_stats().waiting, 0);
    served = 0;
}

/* ---- Tests --------------------------------------------------------------- */

/* A connection as the room hands it out, whatever the memory held: the
 * test is built with S3_IDLE_TEST, which leaves 0xA5 behind. */
static bool clean(const svc_conn_t *c)
{
    static svc_conn_t fresh;
    fresh.tcp = -1;
    fresh.timeout = 9000;
    return !memcmp(c, &fresh, sizeof fresh);
}

/* Outside a fiber nothing waits. */
static void outside(void)
{
    unsigned closes = closed_conn;
    svc_room_stats_t before = svc_room_stats();
    svc_conn_t *a = svc_conn_take();
    REQUIRE_CONN(a);
    CHECK(clean(a));
    CHECK_EQ(svc_room_stats().used, 1);
    CHECK(!svc_conn_take());
    CHECK_EQ(svc_room_stats().refused, before.refused + 1);
    CHECK_EQ(svc_room_stats().waited, before.waited);
    memset(a, 0x5a, sizeof *a);
    svc_conn_give(a);
    CHECK_EQ(svc_room_stats().used, 0);
    svc_conn_give(NULL);
    CHECK_EQ(closed_conn, closes + 1);
    svc_conn_t *b = svc_conn_take();
    CHECK(b == a);
    CHECK(clean(b));
    svc_conn_give(b);
    CHECK_EQ(closed_conn, closes + 2);
}

/* First come, first served, and a later arrival does not jump the line
 * when the connection frees between two of its turns. */
static void line(void)
{
    begin(0);
    CHECK(jobs[0].got && jobs[0].order == 1);
    begin(1);
    begin(2);
    CHECK(!jobs[1].got && !jobs[2].got);
    CHECK_EQ(svc_room_stats().waiting, 2);
    jobs[0].release = true;
    s3_fiber_step(&fibers[0], now);
    CHECK_EQ(fibers[0].state, S3_FIBER_DONE);
    /* Free now, but 1 is first in line: a newcomer must queue. */
    begin(3);
    CHECK(!jobs[3].got);
    CHECK_EQ(svc_room_stats().waiting, 3);
    s3_fiber_step(&fibers[2], now);
    s3_fiber_step(&fibers[3], now);
    CHECK(!jobs[2].got && !jobs[3].got);
    s3_fiber_step(&fibers[1], now);
    CHECK(jobs[1].got && jobs[1].order == 2);
    jobs[1].release = true;
    step_all();
    step_all();
    CHECK(jobs[2].order == 3 && !jobs[3].got);
    jobs[2].release = true;
    step_all();
    step_all();
    CHECK(jobs[3].order == 4);
    CHECK(svc_room_stats().waited >= 3);
    finish();
}

/* A waiter gives up after SVC_ROOM_WAIT and leaves the line. */
static void timeout(void)
{
    svc_room_stats_t before = svc_room_stats();
    begin(0);
    begin(1);
    advance(SVC_ROOM_WAIT - 100);
    CHECK_EQ(fibers[1].state, S3_FIBER_PARKED);
    advance(200);
    CHECK_EQ(fibers[1].state, S3_FIBER_DONE);
    CHECK_EQ(fibers[1].result, -1);
    CHECK_EQ(svc_room_stats().waiting, 0);
    CHECK_EQ(svc_room_stats().refused, before.refused + 1);
    /* The line is empty again: the next one in gets it at once. */
    jobs[0].release = true;
    step_all();
    begin(2);
    CHECK(jobs[2].got);
    finish();
}

/* A cancelled waiter returns at once, without the connection. */
static void cancel(void)
{
    begin(0);
    begin(1);
    begin(2);
    s3_fiber_cancel(&fibers[1]);
    s3_fiber_step(&fibers[1], now);
    CHECK_EQ(fibers[1].state, S3_FIBER_DONE);
    CHECK_EQ(fibers[1].result, -1);
    CHECK_EQ(svc_room_stats().waiting, 1);
    jobs[0].release = true;
    step_all();
    step_all();
    CHECK(jobs[2].got);
    finish();
}

/* A fiber that holds the connection and asks for a second one (FTP's
 * data connection) is refused at once instead of waiting on itself. */
static void self(void)
{
    jobs[0] = (job_t){.again = true};
    CHECK(s3_fiber_start(&fibers[0], stacks[0], sizeof stacks[0], holder, &jobs[0]));
    s3_fiber_step(&fibers[0], now);
    CHECK_EQ(fibers[0].state, S3_FIBER_PARKED);
    CHECK(jobs[0].got);
    CHECK_EQ(svc_room_stats().waiting, 0);
    finish();
}

/* The line has SVC_ROOM_QUEUE places. One more is refused at once. */
static void full(void)
{
    for (unsigned i = 0; i < SVC_ROOM_QUEUE + 1; ++i)
        begin(i);
    CHECK_EQ(svc_room_stats().waiting, SVC_ROOM_QUEUE);
    begin(SVC_ROOM_QUEUE + 1);
    CHECK_EQ(fibers[SVC_ROOM_QUEUE + 1].state, S3_FIBER_DONE);
    CHECK_EQ(fibers[SVC_ROOM_QUEUE + 1].result, -1);
    finish();
}

/* A fiber that breaks while it holds the connection never gives it back.
 * The next taker gets it, with TLS cleared and TCP closed, and a broken
 * waiter leaves the line. */
static void broken(void)
{
    unsigned tcp = closed_tcp, tls = cleared_tls, reclaimed = svc_room_stats().reclaimed;
    begin(0);
    jobs[0].got->tcp = 2;
    /* The stand-in for svc_conn_close leaves this to the wipe. */
    memset(jobs[0].got->url, 0x5a, sizeof jobs[0].got->url);
    begin(1);
    begin(2);
    /* Break the waiter at the head of the line, then the holder. */
    fibers[1].stack[0] ^= 0xff;
    jobs[1].release = true;
    s3_fiber_cancel(&fibers[1]);
    CHECK_EQ(s3_fiber_step(&fibers[1], now), S3_FIBER_BROKEN);
    fibers[0].stack[0] ^= 0xff;
    jobs[0].release = true;
    CHECK_EQ(s3_fiber_step(&fibers[0], now), S3_FIBER_BROKEN);
    CHECK_EQ(s3_fiber_due(&fibers[2], now), 0);
    s3_fiber_step(&fibers[2], now);
    CHECK(jobs[2].got);
    CHECK_EQ(svc_room_stats().reclaimed, reclaimed + 1);
    CHECK_EQ(closed_tcp, tcp + 1);
    CHECK_EQ(last_closed, 2);
    CHECK_EQ(cleared_tls, tls + 1);
    CHECK(clean(jobs[2].got));
    CHECK_EQ(svc_room_stats().used, 1);
    /* The broken fibers are never run again. Later tests use task slots. */
    finish();

    /* Taken back when its owner is forgotten: nobody has it then. */
    begin(3);
    jobs[3].got->tcp = 1;
    fibers[3].stack[0] ^= 0xff;
    jobs[3].release = true;
    CHECK_EQ(s3_fiber_step(&fibers[3], now), S3_FIBER_BROKEN);
    svc_room_forget(&fibers[3]);
    CHECK_EQ(last_closed, 1);
    CHECK_EQ(svc_room_stats().used, 0);
    CHECK_EQ(svc_room_stats().reclaimed, reclaimed + 2);
    svc_conn_t *c = svc_conn_take();
    REQUIRE_CONN(c);
    CHECK(clean(c));
    CHECK_EQ(svc_room_stats().reclaimed, reclaimed + 2);
    svc_conn_give(c);
}

/* ---- Task slots ---------------------------------------------------------- */

static int slept;

static void napper(void *arg)
{
    vTaskDelay((TickType_t)(uintptr_t)arg);
    ++slept;
    vTaskDelete(NULL);
}

static void tasks(void)
{
    TaskHandle_t a = NULL, b = NULL, c = NULL;
    /* With no app open nothing is lent: one task, on the static stack.
     * Weather asks for 9,216 and gets the native stack. */
    CHECK(svc_room_recall());
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "update", 9216, (void *)100, 3, &a, 0), pdPASS);
    CHECK_EQ(svc_task(0)->stack, svc_room_stack(0));
    CHECK_EQ(svc_task(0)->size, SVC_TASK_STACK);
    CHECK(!svc_room_stack(SVC_ROOM_STACKS));
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "news", 4096, (void *)200, 3, &b, 0), pdFAIL);
    /* An app opens: the second task borrows its stack from the page. */
    app_open(18960);
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "news", 4096, (void *)200, 3, &b, 0), pdPASS);
    CHECK(in_page(svc_task(1)->stack, SVC_TASK_STACK));
    CHECK(svc_task(1)->stack >= page + 18960);
    CHECK_EQ(svc_room_stats().leases, 1);
    /* Both slots are taken: busy, at once. */
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "chat", 4096, (void *)1, 3, &c, 0), pdFAIL);
    CHECK(!c);
    /* SSH asks for 20,480: no native slot serves it. */
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "ssh", 20480, NULL, 3, NULL, 0), pdFAIL);
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "x", SVC_TASK_ASK + 1, NULL, 3, NULL, 0), pdFAIL);
    for (unsigned i = 0; i < 6; ++i) {
        now += 50;
        svc_tasks_step(now);
    }
    CHECK_EQ(slept, 2);
    CHECK_EQ(svc_tasks_due(now), UINT32_MAX);
    /* The ended task's stack went back at once. */
    CHECK_EQ(svc_room_stats().leases, 0);
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "chat", SVC_TASK_ASK, (void *)1, 3, &c, 0), pdPASS);
    svc_tasks_step(now);
    now += 5;
    svc_tasks_step(now);
    CHECK_EQ(slept, 3);
}

/* Two tasks want the one connection: the second waits and then gets it. */
static unsigned fetched[2], fetch_order;

static void fetch(void *arg)
{
    unsigned id = (unsigned)(uintptr_t)arg;
    svc_conn_t *c = svc_conn_take();
    if (c) {
        vTaskDelay(300);
        fetched[id] = ++fetch_order;
        svc_conn_give(c);
    }
    vTaskDelete(NULL);
}

static void run_tasks(void)
{
    for (unsigned i = 0; i < 40 && svc_tasks_due(now) != UINT32_MAX; ++i) {
        now += 50;
        svc_tasks_step(now);
    }
}

static void contention(void)
{
    svc_room_stats_t before = svc_room_stats();
    CHECK_EQ(xTaskCreatePinnedToCore(fetch, "weather", 9216, (void *)0, 3, NULL, 0), pdPASS);
    CHECK_EQ(xTaskCreatePinnedToCore(fetch, "news", 8192, (void *)1, 3, NULL, 0), pdPASS);
    run_tasks();
    CHECK_EQ(fetched[0], 1);
    CHECK_EQ(fetched[1], 2);
    CHECK_EQ(svc_room_stats().waited, before.waited + 1);
    CHECK_EQ(svc_room_stats().refused, before.refused);
    CHECK_EQ(svc_room_stats().used, 0);
}

/* A task that ends holding the connection: the next one in the same slot
 * gets it at once. */
static void leak(void *arg)
{
    (void)arg;
    svc_conn_take();
    vTaskDelete(NULL);
}

static void ended(void)
{
    unsigned reclaimed = svc_room_stats().reclaimed;
    CHECK_EQ(xTaskCreatePinnedToCore(leak, "leak", 4096, NULL, 3, NULL, 0), pdPASS);
    run_tasks();
    CHECK_EQ(svc_room_stats().used, 0);
    CHECK_EQ(svc_room_stats().reclaimed, reclaimed + 1);
    fetched[0] = fetch_order = 0;
    CHECK_EQ(xTaskCreatePinnedToCore(fetch, "weather", 9216, (void *)0, 3, NULL, 0), pdPASS);
    run_tasks();
    CHECK_EQ(fetched[0], 1);
}

/* ---- Leases on the lent page ------------------------------------------- */

/* News and Nami's buffers: accounts, the reader, one cover. */
static void *pieces[4];
static bool hold_on;


static void borrower(void *arg)
{
    (void)arg;
    pieces[0] = svc_room_borrow(4896);
    pieces[1] = svc_room_borrow(2460);
    pieces[2] = svc_room_borrow(16384);
    /* Wait for the result, as a download would. */
    while (hold_on && s3_fiber_sleep(1000))
        ;
    svc_room_return(pieces[1]);
    svc_room_return(pieces[0]);
    vTaskDelete(NULL);
}

static void leases(void)
{
    CHECK(!svc_room_borrow(16)); /* outside a fiber */
    app_open(40348);             /* Nami: 25,188 bytes above it */
    CHECK_EQ(svc_room_stats().lent, sizeof page - 40352);
    hold_on = true;
    CHECK_EQ(xTaskCreatePinnedToCore(borrower, "nami", 9216, NULL, 3, NULL, 0), pdPASS);
    svc_tasks_step(now);
    CHECK(pieces[0] && pieces[1] && pieces[2]);
    for (unsigned i = 0; i < 3; ++i)
        CHECK(in_page(pieces[i], 16) && (uintptr_t)pieces[i] % 16 == 0 &&
              (uint8_t *)pieces[i] >= page + 40348);
    CHECK((uint8_t *)pieces[0] >= (uint8_t *)pieces[1] + 2464);
    CHECK((uint8_t *)pieces[1] >= (uint8_t *)pieces[2] + 16384);
    CHECK_EQ(svc_room_stats().leases, 3);
    CHECK_EQ(svc_room_stats().borrowed, 4896 + 2464 + 16384);
    /* The page is full for a second task's stack: refused at once. */
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "chat", 4096, (void *)1, 3, NULL, 0), pdFAIL);
    /* The app closes and the shell wants the page: the holder is
     * cancelled, lets go of everything and the page is the app host's. */
    CHECK(svc_room_recall());
    CHECK_EQ(svc_room_stats().lent, 0);
    CHECK_EQ(svc_room_stats().leases, 0);
    CHECK_EQ(svc_task(0)->state, S3_FIBER_DONE);
    /* Nothing is lent now: no borrowed stack, a static one still works. */
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "update", 4096, (void *)1, 3, NULL, 0), pdPASS);
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "chat", 4096, (void *)1, 3, NULL, 0), pdFAIL);
    run_tasks();

    /* A piece freed between two others is used again, highest first. */
    app_open(1024);
    hold_on = true;
    CHECK_EQ(xTaskCreatePinnedToCore(borrower, "news", 9216, NULL, 3, NULL, 0), pdPASS);
    svc_tasks_step(now);
    void *gap = pieces[1];
    svc_room_return(gap);
    CHECK_EQ(svc_room_stats().leases, 2);
    CHECK(svc_room_lease(svc_task(0), 2000) == (uint8_t *)gap + 464);
    CHECK(!svc_room_lease(svc_task(0), sizeof page));
    CHECK(!svc_room_lease(NULL, 16));
    hold_on = false;
    run_tasks();
    CHECK_EQ(svc_room_stats().leases, 0);
}

/* The Portal wants the page while Chat waits for its reply with three
 * leases out. One recall cancels Chat, which ends within that step, as
 * every wait of a cancelled fiber fails at once. A recall asked from a
 * fiber is refused, and nothing new is lent or borrowed meanwhile. */
static bool recalled_inside;

static void recaller(void *arg)
{
    (void)arg;
    recalled_inside = svc_room_recall();
    vTaskDelete(NULL);
}

static void portal(void)
{
    app_open(18848); /* Chat */
    hold_on = true;
    CHECK_EQ(xTaskCreatePinnedToCore(borrower, "chat", 9216, NULL, 3, NULL, 0), pdPASS);
    svc_tasks_step(now);
    CHECK_EQ(svc_room_stats().leases, 3);
    recalled_inside = true;
    CHECK_EQ(xTaskCreatePinnedToCore(recaller, "x", 4096, NULL, 3, NULL, 0), pdPASS);
    svc_tasks_step(now);
    CHECK(!recalled_inside);
    CHECK_EQ(svc_room_stats().leases, 3);
    /* A second loan is ignored while the first is out. */
    svc_room_lend(page, sizeof page);
    CHECK_EQ(svc_room_stats().lent, sizeof page - 18848);
    CHECK(svc_room_recall());
    CHECK_EQ(svc_task(0)->state, S3_FIBER_DONE);
    CHECK_EQ(svc_room_stats().lent, 0);
    CHECK_EQ(svc_room_stats().leases, 0);
    CHECK(!svc_room_lease(svc_task(0), 16));
    hold_on = false;
    run_tasks();
    /* The next app opens with a fresh loan. */
    app_open(72);
    CHECK_EQ(svc_room_stats().lent, sizeof page - 80);
    CHECK(svc_room_recall());
}

/* A fiber that broke cannot close the sockets in its lease. The stack is
 * told before the memory goes to anybody else, whoever takes it back. What a
 * fiber returns itself is its own business. */
static void lost(void)
{
    enum { FORGET, RECALL, TAKE, WAYS };
    /* Those that never broke: a broken one cannot start again here. */
    static const uint8_t fresh[WAYS] = {2, 4, 5};
    app_open(1024);
    for (int way = 0; way < WAYS; ++way) {
        s3_fiber_t *f = &fibers[fresh[way]];
        begin(fresh[way]);
        void *lease = svc_room_lease(f, 1000);
        CHECK(in_page(lease, 1000));
        unsigned before = forgets;
        f->stack[0] ^= 0xff;
        s3_fiber_cancel(f);
        CHECK_EQ(s3_fiber_step(f, now), S3_FIBER_BROKEN);
        CHECK_EQ(forgets, before);
        if (way == FORGET)
            svc_room_forget(f);
        else if (way == RECALL)
            CHECK(svc_room_recall());
        else
            CHECK(svc_room_lease(f, 16) != NULL);
        CHECK_EQ(forgets, before + 1);
        CHECK(forgotten == lease);
        CHECK_EQ(forgotten_size, 1008); /* All of it, as it was rounded. */
        svc_room_forget(f); /* Its connection, too. */
        CHECK(svc_room_recall());
        app_open(1024);
    }
    finish();
    unsigned before = forgets;
    void *lease = svc_room_scratch(64);
    CHECK(lease != NULL);
    svc_room_return(lease);
    CHECK_EQ(forgets, before);
    CHECK(svc_room_recall());
}

int main(void)
{
    outside();
    line();
    timeout();
    cancel();
    self();
    full();
    broken();
    tasks();
    contention();
    ended();
    leases();
    portal();
    lost();
    svc_room_stats_t s = svc_room_stats();
    printf("svc room: %u waited, %u refused, %u reclaimed\n", s.waited, s.refused, s.reclaimed);
    CHECK(svc_room_recall());
    TEST_END();
}
