/* One upstream socket operation at a time. Neither task waits for the other.
 * Portal replies are bound to both the pairing session and the job ticket. */
#include "sumios/connect.h"
#include "board/keyboard.h"
#include "direct/direct.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "portal/device.h"
#include "radio/radio.h"
#include "system/services.h"
#include "system/settings.h"
#include <stdatomic.h>

typedef struct {
    char app[16], action[24], ticket[17];
    uint8_t owner[32];
    int result;
    size_t space;
    int64_t expires;
    direct_t call;
    char data[];
} job_t;

static portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
static atomic_bool cancelled;
static int64_t deadline;
static job_t *active, *done;

static void discard(job_t *j)
{
    if (j) {
        erase_bytes(j, sizeof *j + j->space);
        free(j);
    }
}
void connect_end_app(void)
{
    job_t *old = NULL;
    taskENTER_CRITICAL(&guard);
    if (active && !active->call.portal)
        atomic_store(&cancelled, true);
    if (done && !done->call.portal) {
        old = done;
        done = NULL;
    }
    taskEXIT_CRITICAL(&guard);
    discard(old);
}
void os_cancel(void)
{
    if (!app_caller())
        return;
    app_hold();
    connect_end_app();
    app_release();
}
bool interrupted(void)
{
    return atomic_load(&cancelled) || esp_timer_get_time() >= deadline;
}
int network_ready(void)
{
    if (!settings_current()->wifi)
        return OS_OFFLINE;
    wifi_facts_t *facts = calloc(1, sizeof *facts);
    if (!facts)
        return OS_FAILED_REQUEST;
    for (int i = 0; i < 200 && !interrupted(); i++) {
        facts->version = 0;
        wifi_facts(facts);
        if (facts->state == RADIO_ONLINE || (i > 10 && facts->state == RADIO_FAILED))
            break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    bool online = facts->state == RADIO_ONLINE;
    free(facts);
    if (!online || interrupted())
        return OS_OFFLINE;
    return radio_room(RADIO_NEED_TLS) ? 0 : OS_FAILED_REQUEST;
}
static void worker(void *arg)
{
    job_t *j = arg;
    direct_t *d = &j->call;
    deadline = esp_timer_get_time() + (eq(d->app, "ftp") ? 300 : 60) * 1000000LL;
    bool wifi = !op(d, "settings") && !op(d, "save") && !op(d, "hosts") && !op(d, "servers");
    if (wifi)
        wifi_hold();
    j->result = direct_run(d);
    if (wifi)
        wifi_release();
    erase_bytes(j->data, (size_t)(d->out - j->data));
    j->expires = esp_timer_get_time() + 15000000;
    taskENTER_CRITICAL(&guard);
    if (!atomic_load(&cancelled)) {
        done = j;
        j = NULL;
    }
    active = NULL;
    taskEXIT_CRITICAL(&guard);
    discard(j);
    keyboard_wake();
    vTaskDelete(NULL);
}
/* A browser may go away before polling. Retire orphaned replies without
 * waiting for the next app to allocate memory. The native job is independent. */
void connect_service_tick(bool stopping)
{
    int64_t now = esp_timer_get_time();
    job_t *old = NULL;
    taskENTER_CRITICAL(&guard);
    if (stopping && active && active->call.portal)
        atomic_store(&cancelled, true);
    if (done && done->call.portal && (stopping || now >= done->expires)) {
        old = done;
        done = NULL;
    }
    taskEXIT_CRITICAL(&guard);
    discard(old);
}

static int start(const char *id, const char *action, const void *input, size_t length, size_t limit,
                 portal_service_t *web)
{
    if (!direct_app(id) ||
        (!web && (eq(action, "save") || eq(action, "settings") || eq(action, "play"))))
        return OS_DENIED;
    if (!action || !action[0] || strlen(action) >= 24 ||
        action[strspn(action, "abcdefghijklmnopqrstuvwxyz")] || !limit || limit > OS_RESPONSE_MAX ||
        length > OS_REQUEST_MAX || (length && (!input || memchr(input, 0, length))))
        return OS_TOO_LARGE;
    size_t space = length + limit + 3;
    job_t *j = calloc(1, sizeof *j + space);
    if (!j)
        return OS_FAILED_REQUEST;
    j->space = space;
    strcpy(j->app, id);
    strcpy(j->action, action);
    if (length)
        memcpy(j->data, input, length);
    j->call = (direct_t){.app = j->app,
                         .action = j->action,
                         .input = j->data,
                         .out = j->data + length + 1 + (((uintptr_t)(j->data + length + 1)) & 1),
                         .limit = limit,
                         .portal = web != NULL};
    if (web) {
        snprintf(j->ticket, sizeof j->ticket, "%08x%08x", (unsigned)esp_random(),
                 (unsigned)esp_random());
        memcpy(web->ticket, j->ticket, sizeof j->ticket);
        memcpy(j->owner, web->owner, sizeof j->owner);
    }
    taskENTER_CRITICAL(&guard);
    bool busy = active || done;
    if (!busy) {
        active = j;
        atomic_store(&cancelled, false);
    }
    taskEXIT_CRITICAL(&guard);
    if (!busy) {
        if (xTaskCreatePinnedToCore(worker, "services", eq(id, "ssh") ? 20480 : 14336, j, 3, NULL,
                                    0) == pdPASS)
            return OS_PENDING;
        taskENTER_CRITICAL(&guard);
        active = NULL;
        taskEXIT_CRITICAL(&guard);
    }
    discard(j);
    return busy ? OS_IN_USE : OS_FAILED_REQUEST;
}
int os_request(const char *action, const void *input, size_t length, size_t limit)
{
    app_hold();
    int r = start(app_caller(), action, input, length, limit, NULL);
    app_release();
    return r;
}

int os_response(void *out, size_t capacity)
{
    if (!app_caller())
        return OS_DENIED;
    app_hold();
    taskENTER_CRITICAL(&guard);
    job_t *j = done && !done->call.portal ? done : NULL;
    if (j)
        done = NULL;
    int r = active && !active->call.portal ? OS_PENDING : OS_FAILED_REQUEST;
    taskEXIT_CRITICAL(&guard);
    if (j) {
        r = j->result;
        if (r > 0) {
            if (!out || (size_t)r > capacity)
                r = OS_TOO_LARGE;
            else
                memcpy(out, j->call.out, r);
        }
        discard(j);
    }
    app_release();
    return r;
}

static void web_free(void *j)
{
    discard(j);
}
int connect_service(portal_service_t *w)
{
    char *args = w->body, *id = strsep(&args, "\n");
    if (!args)
        return OS_DENIED;
    if (eq(id, "poll") || eq(id, "cancel")) {
        if (strlen(args) != 16)
            return OS_DENIED;
        bool cancel = eq(id, "cancel");
        taskENTER_CRITICAL(&guard);
        job_t *j = active ? active : done;
        bool match =
            j && j->call.portal && !memcmp(j->owner, w->owner, 32) && !strcmp(args, j->ticket);
        if (match && active && cancel)
            atomic_store(&cancelled, true);
        bool ready = match && j == done;
        if (ready)
            done = NULL;
        taskEXIT_CRITICAL(&guard);
        if (!match)
            return OS_CHANGED;
        if (!ready)
            return cancel ? 0 : OS_PENDING;
        w->memory = j;
        w->release = web_free;
        w->reply = j->call.out;
        return cancel ? 0 : j->result;
    }
    char *action = strsep(&args, "\n");
    if (!args)
        return OS_DENIED;
    size_t limit = eq(action, "cover")                    ? 18432
                   : eq(id, "news") && eq(action, "list") ? 17999
                   : eq(action, "save")                   ? 1
                   : eq(action, "settings")               ? CONFIG_BYTES
                                                          : 8191;
    return start(id, action, args, strlen(args), limit, w);
}
