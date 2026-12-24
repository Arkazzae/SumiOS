/* The native job layer (svc/jobs.c) on host fibers and the room: one job
 * for the open app, the input copied, the result read once, cancelled at
 * app exit or recall, the 60 s rule on virtual time, and every lease back
 * on the page afterwards. direct_run and the board are stand-ins. */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "../app_account.h"
#include "../svc/net.h"
#include "../svc/room.h"
#include "../svc/system.h"
#include "../svc/tasks.h"
#include "../svc/toolkit.h"
#include "../svc/transport.h"
#include "board/keyboard.h"
#include "direct.h"
#include "radio/radio.h"
#include "sumios/connect.h"
#include "system/services.h"
#include "system/settings.h"

/* ---- Stand-ins -------------------------------------------------------- */

/* The room's connection, never taken here. */
void svc_conn_close(svc_conn_t *c)
{
    c->tcp = -1;
}

void tls_clear(tls_client_t *t)
{
    (void)t;
}

void svc_tcp_close(int handle)
{
    (void)handle;
}

void svc_sockets_forget(const void *memory, size_t size)
{
    (void)memory, (void)size;
}

static const char *caller = "news";
static settings_t settings = {.wifi = true};
static bool online = true;
static unsigned held, woken, runs;
static uint32_t now = 1000;

const char *app_caller(void)
{
    return caller;
}

void app_hold(void)
{
}

void app_release(void)
{
}

const settings_t *settings_current(void)
{
    return &settings;
}

bool svc_net_online(void)
{
    return online;
}

/* How the radio stands while there is no link. */
static bool failed = true;

bool svc_wifi_failed(void)
{
    return failed;
}

void wifi_hold(void)
{
    ++held;
}

void wifi_release(void)
{
    --held;
}

void keyboard_wake(void)
{
    ++woken;
}

bool direct_app(const char *id)
{
    return id && (eq(id, "news") || eq(id, "nami") || eq(id, "ftp") || eq(id, "mail"));
}

void erase_bytes(void *memory, size_t count)
{
    volatile uint8_t *p = memory;
    while (count--)
        *p++ = 0;
}

/* What the open app is told of its account (app_host.c). */
static int says;
static bool may_ask;
static unsigned forms;

void s3_app_account(int what)
{
    says = what;
}

bool s3_app_account_ask(void)
{
    forms += may_ask;
    return may_ask;
}

/* What the stand-in service does: echo the input, write `size` bytes,
 * wait until interrupted, ask for the network, or fail with `code`. */
enum { ECHO, WRITE, WAIT, NETWORK, REFUSE };
static int mode;
static int code;
static size_t size;
static uint32_t waited;
static char seen[64];

int direct_run(direct_t *d)
{
    ++runs;
    snprintf(seen, sizeof seen, "%s %s %s", d->app, d->action, d->input);
    switch (mode) {
    case REFUSE:
        return code;
    case ECHO:
        snprintf(d->out, d->limit, "%s", d->input);
        return (int)strlen(d->out);
    case WRITE:
        if (size > d->limit)
            return OS_TOO_LARGE;
        memset(d->out, 'x', size);
        return (int)size;
    case WAIT: {
        uint32_t from = s3_fiber_now();
        while (!interrupted())
            s3_fiber_sleep(1000);
        waited = s3_fiber_now() - from;
        return OS_FAILED_REQUEST;
    }
    default:
        return network_ready();
    }
}

/* Toolkit's service, and the gate's verdict on the open app. */
static bool genuine;
static unsigned tools;

const char *app_network(size_t *room, bool *official);
const char *app_network(size_t *room, bool *official)
{
    *room = 0;
    *official = genuine;
    return NULL;
}

int svc_toolkit_run(job_t *job)
{
    CHECK(!strcmp(seen, "tools"));
    (void)job;
    return 3;
}

int svc_toolkit_start(const char *action, const char *input, size_t length, size_t limit)
{
    ++tools;
    snprintf(seen, sizeof seen, "tools");
    CHECK(!strcmp(action, "ping") && length == 2 && !memcmp(input, "ab", 2) && limit == 64);
    job_t *job;
    int e = svc_job_start(svc_toolkit_run, sizeof *job, 60000, &job);
    if (e)
        return e;
    job->answer = "yes";
    return OS_PENDING;
}

/* ---- Helpers ---------------------------------------------------------- */

static _Alignas(16) uint8_t page[65536];

/* Run the tasks on virtual time for `ms`, a second a step. */
static void run(uint32_t ms)
{
    for (uint32_t end = now + ms; now < end; now += 1000)
        svc_tasks_step(now);
}

static int wait_response(void *out, size_t capacity)
{
    int r;
    for (unsigned i = 0; (r = os_response(out, capacity)) == OS_PENDING && i < 1000; ++i)
        run(1000);
    return r;
}

/* The same a millisecond a step. */
static int wait_ms(void *out, size_t capacity)
{
    int r;
    for (unsigned i = 0; (r = os_response(out, capacity)) == OS_PENDING && i < 70000; ++i)
        svc_tasks_step(++now);
    return r;
}

/* Nothing left: no lease, no task, the radio let go. A macro, so a
 * failure names the case. */
#define settled()                                                                    \
    do {                                                                             \
        CHECK_EQ(svc_room_stats().leases, 0);                                        \
        CHECK_EQ(svc_tasks_step(now), 0);                                            \
        CHECK_EQ(held, 0);                                                           \
    } while (0)

/* ---- Cases ------------------------------------------------------------ */

static void basics(void)
{
    char out[256];
    mode = ECHO;
    char input[] = "hello";
    CHECK_EQ(os_request("list", input, 5, 64), OS_PENDING);
    /* The input was copied: changing it now changes nothing. */
    memcpy(input, "XXXXX", 5);
    CHECK_EQ(svc_room_stats().leases, 1);
    CHECK_EQ(os_request("list", "", 0, 64), OS_IN_USE);
    CHECK_EQ(wait_response(out, sizeof out), 5);
    CHECK(!memcmp(out, "hello", 5));
    CHECK(!strcmp(seen, "news list hello"));
    CHECK(woken > 0);
    /* Read once. */
    CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
    settled();

    /* Validation as the release. */
    CHECK_EQ(os_request("save", "", 0, 64), OS_DENIED);
    CHECK_EQ(os_request("settings", "", 0, 64), OS_DENIED);
    CHECK_EQ(os_request("play", "", 0, 64), OS_DENIED);
    CHECK_EQ(os_request("List", "", 0, 64), OS_TOO_LARGE);
    CHECK_EQ(os_request("list", "", 0, 0), OS_TOO_LARGE);
    CHECK_EQ(os_request("list", "", 0, OS_RESPONSE_MAX + 1), OS_TOO_LARGE);
    CHECK_EQ(os_request("list", "a\0b", 3, 64), OS_TOO_LARGE);
    caller = "paint";
    CHECK_EQ(os_request("list", "", 0, 64), OS_DENIED);
    caller = NULL;
    CHECK_EQ(os_request("list", "", 0, 64), OS_DENIED);
    CHECK_EQ(os_response(out, sizeof out), OS_DENIED);
    caller = "news";
    settled();

    /* A result too large for the caller's buffer is used up. */
    mode = WRITE;
    size = 100;
    CHECK_EQ(os_request("list", "", 0, 200), OS_PENDING);
    CHECK_EQ(wait_response(out, 50), OS_TOO_LARGE);
    CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
    settled();
    CHECK_EQ(os_request("list", "", 0, 200), OS_PENDING);
    run(2000);
    CHECK_EQ(os_response(NULL, 0), OS_TOO_LARGE);
    settled();
    /* The service's own limit. */
    size = 300;
    CHECK_EQ(os_request("list", "", 0, 200), OS_PENDING);
    CHECK_EQ(wait_response(out, sizeof out), OS_TOO_LARGE);
    settled();
}

static void cancels(void)
{
    char out[64];
    mode = WAIT;
    /* Cancelled while it runs: it ends at once, the page is free. */
    CHECK_EQ(os_request("list", "", 0, 64), OS_PENDING);
    run(5000);
    CHECK_EQ(os_response(out, sizeof out), OS_PENDING);
    os_cancel();
    CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
    settled();
    /* Cancelled before it ever ran. */
    CHECK_EQ(os_request("list", "", 0, 64), OS_PENDING);
    unsigned before = runs;
    os_cancel();
    settled();
    CHECK_EQ(runs, before);
    /* Cancelled with its answer waiting. */
    mode = ECHO;
    CHECK_EQ(os_request("list", "a", 1, 64), OS_PENDING);
    run(2000);
    CHECK_EQ(svc_room_stats().leases, 1);
    os_cancel();
    CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
    settled();
    /* Only an app cancels. */
    mode = WAIT;
    CHECK_EQ(os_request("list", "", 0, 64), OS_PENDING);
    run(2000);
    caller = NULL;
    os_cancel();
    caller = "news";
    CHECK_EQ(os_response(out, sizeof out), OS_PENDING);
    /* The app exits: the job goes with it. */
    connect_end_app();
    settled();
    CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
    /* A recall while it runs: the page goes, the worker ends. */
    CHECK_EQ(os_request("list", "", 0, 64), OS_PENDING);
    run(2000);
    CHECK(svc_room_recall());
    CHECK_EQ(svc_room_stats().leases, 0);
    CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
    CHECK_EQ(svc_tasks_step(now), 0);
    CHECK_EQ(held, 0);
    /* Nothing lent: no room for a job. */
    CHECK_EQ(os_request("list", "", 0, 64), OS_FAILED_REQUEST);
    CHECK_EQ(svc_tasks_step(now), 0);
    /* A page too small for the answer asked for. */
    svc_room_lend(page, 4096);
    CHECK_EQ(os_request("list", "", 0, 8192), OS_FAILED_REQUEST);
    settled();
    CHECK(svc_room_recall());
    svc_room_lend(page, sizeof page);
}

static void deadlines(void)
{
    char out[64];
    mode = WAIT;
    /* 60 s for a job, on fiber time. */
    CHECK_EQ(os_request("list", "", 0, 64), OS_PENDING);
    CHECK_EQ(wait_response(out, sizeof out), OS_FAILED_REQUEST);
    CHECK(waited >= 60000 && waited < 62000);
    settled();
    /* 300 s for FTP. */
    caller = "ftp";
    CHECK_EQ(os_request("get", "", 0, 64), OS_PENDING);
    CHECK_EQ(wait_response(out, sizeof out), OS_FAILED_REQUEST);
    CHECK(waited >= 300000 && waited < 302000);
    caller = "news";
    settled();
    /* Another fiber that runs a service is stopped only by its cancel. */
    CHECK(!interrupted());
}

static void network(void)
{
    char out[64];
    mode = NETWORK;
    CHECK_EQ(os_request("list", "", 0, 64), OS_PENDING);
    CHECK_EQ(wait_response(out, sizeof out), 0);
    settled();
    settings.wifi = false;
    CHECK_EQ(os_request("list", "", 0, 64), OS_PENDING);
    CHECK_EQ(wait_response(out, sizeof out), OS_OFFLINE);
    settings.wifi = true;
    settled();
    /* A radio that failed: offline after about a second, not at once. */
    online = false;
    uint32_t from = now;
    CHECK_EQ(os_request("list", "", 0, 64), OS_PENDING);
    CHECK_EQ(wait_ms(out, sizeof out), OS_OFFLINE);
    CHECK(now - from >= 1000 && now - from < 2000);
    settled();
    /* One that was off joins for eight seconds. The first request waits. */
    failed = false;
    from = now;
    CHECK_EQ(os_request("list", "", 0, 64), OS_PENDING);
    while (now - from < 8000) {
        svc_tasks_step(++now);
        CHECK_EQ(os_response(out, sizeof out), OS_PENDING);
        CHECK_EQ(held, 1);
    }
    online = true;
    CHECK_EQ(wait_ms(out, sizeof out), 0);
    CHECK(now - from < 8300);
    settled();
    /* It fails after five, or is switched off, or never comes to an end. */
    for (int how = 0; how < 3; ++how) {
        online = failed = false;
        from = now;
        CHECK_EQ(os_request("list", "", 0, 64), OS_PENDING);
        for (unsigned i = 0; i < 5000; ++i)
            svc_tasks_step(++now);
        failed = how == 0;
        settings.wifi = how != 1;
        CHECK_EQ(wait_ms(out, sizeof out), OS_OFFLINE);
        CHECK(how < 2 ? now - from < 5300 : now - from >= 20000 && now - from < 21000);
        settings.wifi = true;
        settled();
    }
    online = failed = true;
}

/* While the pool is held for the arena every request is offline at once, with
 * nothing taken and nothing left for later. */
static void lent_out(void)
{
    char out[64];
    mode = ECHO;
    unsigned before = runs;
    CHECK(svc_room_recall());
    svc_tasks_hold(true, NULL);
    for (int i = 0; i < 2; ++i) {
        CHECK_EQ(os_request("list", "", 0, 64), OS_OFFLINE);
        CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
        os_cancel();
    }
    CHECK_EQ(os_request("List", "", 0, 64), OS_TOO_LARGE);
    settled();
    CHECK_EQ(runs, before);
    svc_tasks_hold(false, NULL);
    svc_room_lend(page, sizeof page);
    CHECK_EQ(os_request("list", "abc", 3, 64), OS_PENDING);
    CHECK_EQ(wait_response(out, sizeof out), 3);
    settled();
}

/* Back to back at the largest answer, in the page above Nami. */
static void largest(void)
{
    static char out[OS_RESPONSE_MAX];
    static char input[OS_REQUEST_MAX];
    CHECK(svc_room_recall());
    svc_room_lend(page, 25188);
    mode = WRITE;
    size = OS_RESPONSE_MAX;
    memset(input, 'a', sizeof input);
    caller = "nami";
    for (unsigned i = 0; i < 3; ++i) {
        CHECK_EQ(os_request("albums", NULL, 0, OS_RESPONSE_MAX), OS_PENDING);
        CHECK_EQ(wait_response(out, sizeof out), OS_RESPONSE_MAX);
        settled();
    }
    /* Read, then ask again in the same turn, and cancel, then ask again:
     * the worker is gone at once, so the next one gets the static task
     * slot and the page, never a borrowed stack. */
    CHECK_EQ(os_request("albums", NULL, 0, OS_RESPONSE_MAX), OS_PENDING);
    CHECK_EQ(wait_response(out, sizeof out), OS_RESPONSE_MAX);
    CHECK_EQ(svc_room_stats().leases, 0);
    CHECK_EQ(os_request("albums", NULL, 0, OS_RESPONSE_MAX), OS_PENDING);
    CHECK_EQ(svc_room_stats().leases, 1);
    run(1000);
    os_cancel();
    CHECK_EQ(os_request("albums", NULL, 0, OS_RESPONSE_MAX), OS_PENDING);
    CHECK_EQ(svc_room_stats().leases, 1);
    CHECK_EQ(wait_response(out, sizeof out), OS_RESPONSE_MAX);
    settled();
    /* The largest input and answer together do not fit there. */
    CHECK_EQ(os_request("albums", input, sizeof input, OS_RESPONSE_MAX), OS_FAILED_REQUEST);
    settled();
    caller = "news";
    CHECK(svc_room_recall());
}

/* Toolkit's service is for the package that the gate found official. The id
 * is not enough, and neither is the verdict with another id. */
static void toolkit(void)
{
    static const char *const actions[] = {"info", "scan", "ping", "ports", "wake", "list", "Ping"};
    char out[64];
    mode = ECHO;
    unsigned before = runs, was = woken;
    caller = "toolkit";
    for (unsigned i = 0; i < sizeof actions / sizeof *actions; ++i) {
        CHECK_EQ(os_request(actions[i], "ab", 2, 64), OS_DENIED);
        CHECK_EQ(svc_room_stats().leases, 0);
        CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
        run(2000);
        settled();
    }
    CHECK(!tools && runs == before && woken == was);
    genuine = true;
    static const char *const others[] = {"toolkits", "tool", "Toolkit", "", "paint"};
    for (unsigned i = 0; i < sizeof others / sizeof *others; ++i) {
        caller = others[i];
        CHECK_EQ(os_request("ping", "ab", 2, 64), OS_DENIED);
    }
    /* Nor does it change what another service answers. */
    caller = "news";
    CHECK_EQ(os_request("list", "ab", 2, 64), OS_PENDING);
    CHECK_EQ(wait_response(out, sizeof out), 2);
    CHECK(!tools && runs == before + 1);
    caller = "toolkit";
    CHECK_EQ(os_request("ping", "ab", 2, 64), OS_PENDING);
    CHECK_EQ(os_request("ping", "ab", 2, 64), OS_IN_USE);
    CHECK_EQ(wait_response(out, sizeof out), 3);
    CHECK(!memcmp(out, "yes", 3));
    /* The rules of every request come before the service. */
    unsigned asked = tools;
    CHECK_EQ(os_request("Ping", "ab", 2, 64), OS_TOO_LARGE);
    CHECK_EQ(os_request("ping", "a\0", 2, 64), OS_TOO_LARGE);
    CHECK_EQ(os_request("ping", NULL, 2, 64), OS_TOO_LARGE);
    CHECK_EQ(os_request("ping", "ab", 2, OS_RESPONSE_MAX + 1), OS_TOO_LARGE);
    CHECK_EQ(tools, asked);
    genuine = false;
    CHECK_EQ(os_request("ping", "ab", 2, 64), OS_DENIED);
    caller = "news";
    settled();
}

/* The system hears what a service said of the account, once the app has
 * its answer, and only that asks for the form. */
static void account(void)
{
    static const struct { int code, says; } answers[] = {
        {OS_UNCONFIGURED, S3_APP_ACCOUNT_MISSING}, {OS_DENIED, S3_APP_ACCOUNT_REFUSED},
        {OS_OFFLINE, S3_APP_ACCOUNT_FINE},         {OS_FAILED_REQUEST, S3_APP_ACCOUNT_FINE},
        {OS_CHANGED, S3_APP_ACCOUNT_FINE},
    };
    char out[64];
    caller = "news";
    mode = REFUSE;
    for (unsigned i = 0; i < sizeof answers / sizeof *answers; ++i) {
        code = answers[i].code;
        says = -1;
        CHECK_EQ(os_request("list", "", 0, 64), OS_PENDING);
        CHECK_EQ(os_response(out, sizeof out), OS_PENDING);
        CHECK_EQ(says, -1);
        CHECK_EQ(wait_response(out, sizeof out), code);
        CHECK_EQ(says, answers[i].says);
        settled();
    }
    mode = ECHO;
    says = -1;
    CHECK_EQ(os_request("list", "a", 1, 64), OS_PENDING);
    CHECK_EQ(wait_response(out, sizeof out), 1);
    CHECK_EQ(says, S3_APP_ACCOUNT_FINE);
    /* A question without an answer says nothing. */
    says = -1;
    CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
    CHECK_EQ(says, -1);
    /* The app asks for the form: no job, no lease, no word of the values. */
    unsigned before = runs, had = forms;
    may_ask = true;
    CHECK_EQ(os_request("settings", "", 0, 1), OS_PENDING);
    CHECK_EQ(forms, had + 1);
    CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
    may_ask = false;
    CHECK_EQ(os_request("settings", "", 0, 1), OS_DENIED);
    caller = NULL;
    may_ask = true;
    CHECK_EQ(os_request("settings", "", 0, 1), OS_DENIED);
    may_ask = false;
    CHECK_EQ(forms, had + 1);
    CHECK_EQ(runs, before);
    caller = "news";
    settled();
}

int main(void)
{
    svc_room_lend(page, sizeof page);
    basics();
    cancels();
    deadlines();
    network();
    lent_out();
    toolkit();
    account();
    largest();
    CHECK_EQ(svc_room_stats().leases, 0);
    if (!test_failures)
        printf("jobs on fibers and the room pass\n");
    TEST_END();
}
