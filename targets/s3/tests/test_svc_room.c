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

_Static_assert(SVC_CONNECTIONS == 1 && SVC_TASKS == 2 && SVC_TASK_STACK == 6144,
               "the test expects the board's room");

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

/* Outside a fiber nothing waits. */
static void outside(void)
{
    svc_room_stats_t before = svc_room_stats();
    svc_conn_t *a = svc_conn_take();
    CHECK(a && a->used && a->tcp == -1 && a->timeout == 9000 && !a->identity);
    CHECK(!svc_conn_take());
    CHECK_EQ(svc_room_stats().refused, before.refused + 1);
    CHECK_EQ(svc_room_stats().waited, before.waited);
    svc_conn_give(a);
    CHECK(!a->used);
    svc_conn_give(NULL);
    svc_conn_t *b = svc_conn_take();
    CHECK(b == a);
    svc_conn_give(b);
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
    CHECK_EQ(jobs[2].got->tcp, -1);
    /* The broken fibers are never run again. Later tests use task slots. */
    finish();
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
    /* Weather asks for 9,216 and gets the native stack. */
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "weather", 9216, (void *)100, 3, &a, 0), pdPASS);
    CHECK_EQ(svc_task(0)->stack, svc_room_stack(0));
    CHECK_EQ(svc_task(0)->size, SVC_TASK_STACK);
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "news", 4096, (void *)200, 3, &b, 0), pdPASS);
    CHECK_EQ(svc_task(1)->stack, svc_room_stack(1));
    /* Both slots are taken: busy, at once. */
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "chat", 4096, (void *)1, 3, &c, 0), pdFAIL);
    CHECK(!c);
    CHECK(!svc_room_stack(SVC_TASKS));
    /* SSH asks for 20,480: no native slot serves it. */
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "ssh", 20480, NULL, 3, NULL, 0), pdFAIL);
    CHECK_EQ(xTaskCreatePinnedToCore(napper, "x", SVC_TASK_ASK + 1, NULL, 3, NULL, 0), pdFAIL);
    for (unsigned i = 0; i < 6; ++i) {
        now += 50;
        svc_tasks_step(now);
    }
    CHECK_EQ(slept, 2);
    CHECK_EQ(svc_tasks_due(now), UINT32_MAX);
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

static void contention(void)
{
    svc_room_stats_t before = svc_room_stats();
    CHECK_EQ(xTaskCreatePinnedToCore(fetch, "weather", 9216, (void *)0, 3, NULL, 0), pdPASS);
    CHECK_EQ(xTaskCreatePinnedToCore(fetch, "news", 8192, (void *)1, 3, NULL, 0), pdPASS);
    for (unsigned i = 0; i < 40 && svc_tasks_due(now) != UINT32_MAX; ++i) {
        now += 50;
        svc_tasks_step(now);
    }
    CHECK_EQ(fetched[0], 1);
    CHECK_EQ(fetched[1], 2);
    CHECK_EQ(svc_room_stats().waited, before.waited + 1);
    CHECK_EQ(svc_room_stats().refused, before.refused);
    CHECK_EQ(svc_room_stats().used, 0);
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
    svc_room_stats_t s = svc_room_stats();
    printf("svc room: %u waited, %u refused, %u reclaimed\n", s.waited, s.refused, s.reclaimed);
    TEST_END();
}
