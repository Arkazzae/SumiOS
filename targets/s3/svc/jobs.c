/* The release job layer (components/system/src/connect.c) for the open
 * app, on a service fiber and the room. Same calls and results: one job
 * at a time, the input copied, the result read once, cancelled when the
 * app ends, 60 s for a job (300 s for FTP) on fiber time.
 *
 * Memory: the job, its input and its answer are one lease on the page
 * the open app lends to the room (room.h), held by the worker's fiber.
 * The worker runs direct_run, then parks until the app reads the result
 * or the job is cancelled, so the lease lives exactly as long as the
 * answer is wanted. Reading or cancelling ends the worker at once, here,
 * so the next job finds its task slot and page free. A recall (the app
 * closes, the page goes elsewhere) cancels and steps the worker like any
 * other holder. Nothing here is static but the few words below.
 *
 * Not ported: the paired browser's jobs (connect_service), which the
 * native Portal does not make. */
#include "direct.h"
#include "net.h"
#include "room.h"
#include "tasks.h"
#include "board/keyboard.h"
#include "freertos/task.h"
#include "radio/radio.h"
#include "system/services.h"
#include "system/settings.h"

enum { JOB_TIME = 60000, FTP_TIME = 300000, LINK_TRIES = 11, LINK_PAUSE = 100 };

typedef struct {
    char app[16], action[24];
    int result;
    size_t space;
    direct_t call;
    char data[];
} job_t;

/* Nothing runs between two parks, so these need no lock. */
typedef struct {
    TaskHandle_t task; /* the worker while it lives */
    job_t *lease;      /* the worker's lease while it lives */
    job_t *job;        /* the same, NULL once read or cancelled */
    bool done;         /* the result waits to be read */
    uint32_t start, limit;
} jobs_t;
static jobs_t one;

static bool alive(const s3_fiber_t *f)
{
    return f->state == S3_FIBER_READY || f->state == S3_FIBER_PARKED;
}

/* A worker that broke (its stack canary) never runs again and its lease
 * is gone: forget the job. One that ended has already cleared these. */
static void tidy(void)
{
    s3_fiber_t *f = svc_task_fiber(one.task);
    if (f && !alive(f))
        one = (jobs_t){0};
}

/* Detach the job and end its worker now. A cancelled fiber's waits fail
 * at once, so it ends within the room's recall steps. From a fiber (never
 * the case for an app call) the worker ends at its next step instead. */
static void finish(void)
{
    tidy();
    one.job = NULL;
    one.done = false;
    s3_fiber_t *f = svc_task_fiber(one.task);
    if (!f)
        return;
    s3_fiber_cancel(f);
    for (unsigned i = 0; i < SVC_ROOM_RECALL_STEPS && alive(f) && !s3_fiber_self(); ++i)
        s3_fiber_step(f, f->now);
}

static bool detached(void *job)
{
    return one.job != job;
}

static void worker(void *arg)
{
    (void)arg;
    /* Its lease even when the job was dropped before it ever ran. */
    job_t *j = one.lease;
    if (j) {
        if (one.job == j && !s3_fiber_cancelled()) {
            one.start = s3_fiber_now();
            one.limit = eq(j->app, "ftp") ? FTP_TIME : JOB_TIME;
            wifi_hold();
            int result = direct_run(&j->call);
            wifi_release();
            erase_bytes(j->data, (size_t)(j->call.out - j->data));
            if (one.job == j && !s3_fiber_cancelled()) {
                j->result = result;
                one.done = true;
                keyboard_wake();
                /* Hold the answer until it is read or cancelled. */
                s3_fiber_park(detached, j, S3_FIBER_FOREVER);
            }
        }
        erase_bytes(j, sizeof *j + j->space);
        svc_room_return(j);
    }
    if (one.lease == j)
        one.lease = NULL;
    if (one.job == j) {
        one.job = NULL;
        one.done = false;
    }
    if (one.task && svc_task_fiber(one.task) == s3_fiber_self())
        one.task = NULL;
    vTaskDelete(NULL);
}

void connect_end_app(void)
{
    finish();
}

void os_cancel(void)
{
    if (app_caller())
        finish();
}

/* Cancelled, and for the app's job also past its time. Another fiber
 * that runs a direct service is stopped only by its cancel. */
bool interrupted(void)
{
    if (s3_fiber_cancelled())
        return true;
    if (!one.task || svc_task_fiber(one.task) != s3_fiber_self())
        return false;
    return !one.job || s3_fiber_now() - one.start >= one.limit;
}

/* The service link stands for Wi-Fi: a link that comes up within about a
 * second is waited for, as the release waits for a radio that failed. */
int network_ready(void)
{
    if (!settings_current()->wifi)
        return OS_OFFLINE;
    for (unsigned i = 0; i < LINK_TRIES && !interrupted(); ++i) {
        if (svc_net_online())
            return 0;
        s3_fiber_sleep(LINK_PAUSE);
    }
    return OS_OFFLINE;
}

static int start(const char *id, const char *action, const void *input, size_t length, size_t limit)
{
    if (!direct_app(id) || eq(action, "save") || eq(action, "settings") || eq(action, "play"))
        return OS_DENIED;
    if (!action || !action[0] || strlen(action) >= 24 ||
        action[strspn(action, "abcdefghijklmnopqrstuvwxyz")] || !limit || limit > OS_RESPONSE_MAX ||
        length > OS_REQUEST_MAX || (length && (!input || memchr(input, 0, length))))
        return OS_TOO_LARGE;
    tidy();
    if (one.job || one.task)
        return OS_IN_USE;
    /* The worker first, so the lease has a holder. It does not run before
     * the next scheduler turn, and without a job it ends at once. */
    TaskHandle_t task;
    if (xTaskCreatePinnedToCore(worker, "services", SVC_TASK_STACK, NULL, 3, &task, 0) != pdPASS)
        return OS_FAILED_REQUEST;
    one.task = task;
    size_t space = length + limit + 3;
    job_t *j = svc_room_lease(svc_task_fiber(task), sizeof *j + space);
    if (!j) {
        finish();
        return OS_FAILED_REQUEST;
    }
    memset(j, 0, sizeof *j + space);
    j->space = space;
    strcpy(j->app, id);
    strcpy(j->action, action);
    if (length)
        memcpy(j->data, input, length);
    one.lease = j;
    j->call = (direct_t){.app = j->app,
                         .action = j->action,
                         .input = j->data,
                         .out = j->data + length + 1 + (((uintptr_t)(j->data + length + 1)) & 1),
                         .limit = limit};
    one.job = j;
    return OS_PENDING;
}

int os_request(const char *action, const void *input, size_t length, size_t limit)
{
    app_hold();
    int r = start(app_caller(), action, input, length, limit);
    app_release();
    return r;
}

int os_response(void *out, size_t capacity)
{
    if (!app_caller())
        return OS_DENIED;
    tidy();
    if (!one.job)
        return OS_FAILED_REQUEST;
    if (!one.done)
        return OS_PENDING;
    job_t *j = one.job;
    int r = j->result;
    if (r > 0) {
        if (!out || (size_t)r > capacity)
            r = OS_TOO_LARGE;
        else
            memcpy(out, j->call.out, (size_t)r);
    }
    finish();
    return r;
}
