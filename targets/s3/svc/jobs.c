/* The release job layer for the open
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
 * other holder. Nothing here is static but the few words below. A job of
 * os_http (app_http.c) is the same job with another run (jobs.h).
 *
 * Not ported: the paired browser's jobs (connect_service), which the
 * native Portal does not make. */
#include "direct.h"
#include "jobs.h"
#include "net.h"
#include "room.h"
#include "system.h"
#include "tasks.h"
#include "toolkit.h"
#include "board/keyboard.h"
#include "freertos/task.h"
#include "radio/radio.h"
#include "system/services.h"
#include "system/settings.h"
#include "../app_account.h"

/* app_host.c: whether the gate found the open app's package official. */
const char *app_network(size_t *room, bool *official);

enum { JOB_TIME = 60000, FTP_TIME = 300000, LINK_TRIES = 200, LINK_STALE = 10, LINK_PAUSE = 100 };

typedef struct {
    job_t job;
    char app[16], action[24];
    direct_t call;
    char data[];
} direct_job_t;

/* Nothing runs between two parks, so these need no lock. */
typedef struct {
    TaskHandle_t task; /* the worker while it lives */
    job_t *lease;      /* the worker's lease while it lives */
    job_t *job;        /* the same, NULL once read or cancelled */
    bool done;         /* the result waits to be read */
    uint32_t start;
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
void svc_job_finish(void)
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
            wifi_hold();
            int result = j->run(j);
            wifi_release();
            if (one.job == j && !s3_fiber_cancelled()) {
                j->result = result;
                one.done = true;
                keyboard_wake();
                /* Hold the answer until it is read or cancelled. */
                s3_fiber_park(detached, j, S3_FIBER_FOREVER);
            }
        }
        erase_bytes(j, j->size);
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
    svc_job_finish();
}

void os_cancel(void)
{
    if (app_caller())
        svc_job_finish();
}

/* Cancelled, and for the app's job also past its time. Another fiber
 * that runs a direct service is stopped only by its cancel. */
bool interrupted(void)
{
    if (s3_fiber_cancelled())
        return true;
    if (!one.task || svc_task_fiber(one.task) != s3_fiber_self())
        return false;
    return !one.job || s3_fiber_now() - one.start >= one.job->limit;
}

uint32_t svc_job_deadline(void)
{
    return one.start + (one.job ? one.job->limit : 0);
}

/* The worker holds Wi-Fi, so a radio that was off starts, joins and gets an
 * address now. As in the release: up to 20 s for that, and offline once it
 * has failed. A failure in the first second may be that of an earlier attempt. */
int network_ready(void)
{
    for (unsigned i = 0; i < LINK_TRIES && !interrupted() && settings_current()->wifi; ++i) {
        if (svc_net_online())
            return 0;
        if (i > LINK_STALE && svc_wifi_failed())
            break;
        s3_fiber_sleep(LINK_PAUSE);
    }
    return OS_OFFLINE;
}

int svc_job_start(job_run_t *run, size_t size, uint32_t limit, job_t **out)
{
    tidy();
    if (one.job || one.task)
        return OS_IN_USE;
    if (svc_tasks_held())
        return OS_OFFLINE;
    /* The worker first, so the lease has a holder. It does not run before
     * the next scheduler turn, and without a job it ends at once. */
    TaskHandle_t task;
    if (xTaskCreatePinnedToCore(worker, "services", SVC_TASK_STACK, NULL, 3, &task, 0) != pdPASS)
        return OS_FAILED_REQUEST;
    one.task = task;
    job_t *j = svc_room_lease(svc_task_fiber(task), size);
    if (!j) {
        svc_job_finish();
        return OS_TOO_LARGE;
    }
    memset(j, 0, size);
    *j = (job_t){.run = run, .limit = limit, .size = size};
    one.lease = one.job = *out = j;
    return 0;
}

static bool received(void *job)
{
    return detached(job) || !one.done;
}

bool svc_job_part(job_t *job, int size)
{
    if (interrupted() || one.job != job)
        return false;
    job->result = size;
    one.done = true;
    keyboard_wake();
    bool ok = s3_fiber_park(received, job, svc_job_deadline() - s3_fiber_now());
    one.done = false;
    return ok && !interrupted();
}

int svc_job_read(job_run_t *run, void *out, size_t capacity, job_t **job)
{
    tidy();
    *job = NULL;
    if (!one.job || one.job->run != run)
        return OS_FAILED_REQUEST;
    if (!one.done)
        return OS_PENDING;
    job_t *j = *job = one.job;
    if (j->result <= 0)
        return j->result;
    if (!out || (size_t)j->result > capacity)
        return OS_TOO_LARGE;
    memcpy(out, j->answer, (size_t)j->result);
    one.done = false; /* A streaming worker can refill the same space now. */
    return j->result;
}

/* ---- The direct services ---- */

static int direct(job_t *job)
{
    direct_job_t *j = (direct_job_t *)job;
    int result = direct_run(&j->call);
    erase_bytes(j->data, (size_t)(j->call.out - j->data));
    return result;
}

static bool official(void)
{
    size_t room;
    bool yes = false;
    app_network(&room, &yes);
    return yes;
}

static int start(const char *id, const char *action, const void *input, size_t length, size_t limit)
{
    /* Toolkit looks around the network, so its id alone is not enough: any
     * package may carry it. Without the verdict nothing of it goes on. */
    bool tools = id && eq(id, SVC_TOOLKIT);
    if (tools && !official()) {
        svc_job_finish();
        return OS_DENIED;
    }
    if (id && eq(action, "settings")) /* The system's own form, for its owner. */
        return s3_app_account_ask() ? OS_PENDING : OS_DENIED;
    if ((!tools && !direct_app(id)) || eq(action, "save") || eq(action, "play"))
        return OS_DENIED;
    if (!action || !action[0] || strlen(action) >= 24 ||
        action[strspn(action, "abcdefghijklmnopqrstuvwxyz")] || !limit || limit > OS_RESPONSE_MAX ||
        length > OS_REQUEST_MAX || (length && (!input || memchr(input, 0, length))))
        return OS_TOO_LARGE;
    if (tools)
        return svc_toolkit_start(action, input, length, limit);
    job_t *job;
    int e = svc_job_start(direct, sizeof(direct_job_t) + length + limit + 3,
                          eq(id, "ftp") ? FTP_TIME : JOB_TIME, &job);
    if (e)
        return e == OS_TOO_LARGE ? OS_FAILED_REQUEST : e;
    direct_job_t *j = (direct_job_t *)job;
    strcpy(j->app, id);
    strcpy(j->action, action);
    if (length)
        memcpy(j->data, input, length);
    char *out = j->data + length + 1;
    out += (uintptr_t)out & 1;
    j->call = (direct_t){
        .app = j->app, .action = j->action, .input = j->data, .out = out, .limit = limit};
    j->job.answer = out;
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
    const char *id = app_caller();
    if (!id)
        return OS_DENIED;
    job_t *job;
    bool tools = eq(id, SVC_TOOLKIT);
    int r = svc_job_read(tools ? svc_toolkit_run : direct, out, capacity, &job);
    if (job)
        svc_job_finish();
    /* The system says so over the app, and offers the form (account.h). */
    if (job && !tools)
        s3_app_account(r == OS_UNCONFIGURED ? S3_APP_ACCOUNT_MISSING
                       : r == OS_DENIED     ? S3_APP_ACCOUNT_REFUSED
                                            : S3_APP_ACCOUNT_FINE);
    return r;
}
