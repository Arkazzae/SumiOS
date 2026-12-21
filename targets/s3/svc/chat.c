/* The release chat service (components/system/src/chat.c) on the native
 * service layer. Same calls, states and rules: one request at a time, the
 * answer detached at once on cancel and the slot busy until the worker
 * has cleaned up, no redirects, no retries, 90 s for the whole exchange.
 * chat_wire.c is linked unchanged for the profile, the body and the
 * reader. The POST goes through svc_http_open with its body and fields.
 *
 * Memory is fixed: the request (profile, body, then reader) and the
 * answer are static. While a request runs, os_chat_settings returns the
 * settings that request was checked against instead of reading the card
 * again into the busy buffer, or nothing if the app has not read them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "svc.h"
#include "../fiber.h"
#include "../../../components/system/src/chat_wire.h"
#include "../../../components/system/src/files.h"
#include "board/keyboard.h"
#include "freertos/task.h"
#include "radio/radio.h"
#include "system/services.h"
#include "system/settings.h"

enum { DEADLINE = 90000, TASK_STACK = 9216 };

typedef struct {
    chat_profile_t profile;
    union {
        char config[CHAT_CONFIG];
        char body[CHAT_BODY];
        chat_reader_t reader;
    };
} request_t;

static request_t request;
static char reply[OS_CHAT_REPLY];
/* Nothing runs between two parks, so these need no lock. */
static bool cancelled, busy;
static TaskHandle_t worker_task;
static os_chat_state_t state;
static char *answer;
static unsigned selected = OS_CHAT_CUSTOM;
static os_chat_settings_t shown;

static void wipe(void *ptr, size_t n)
{
    volatile unsigned char *p = ptr;
    while (n--)
        *p++ = 0;
}

static bool load(request_t *r)
{
    bool ok = files_chat(r->config, CHAT_CONFIG) && chat_profile(&r->profile, selected, r->config);
    wipe(r->config, CHAT_CONFIG);
    return ok;
}

bool os_chat_settings(os_chat_settings_t *out)
{
    if (!app_is_chat() || !out)
        return false;
    if (busy) {
        *out = shown;
        return shown.url[0] != 0;
    }
    app_hold();
    bool ok = load(&request);
    shown = ok ? request.profile.settings : (os_chat_settings_t){0};
    *out = shown;
    wipe(&request, sizeof request);
    app_release();
    return ok;
}

/* The worker's next wait fails at once, so it ends without waiting for
 * the server. */
static void clear(void)
{
    cancelled = true;
    if (busy && worker_task)
        vTaskDelete(worker_task);
    if (answer)
        wipe(answer, OS_CHAT_REPLY);
    answer = NULL;
    state = OS_CHAT_IDLE;
}

void chat_end_app(void)
{
    clear();
    selected = OS_CHAT_CUSTOM;
    shown = (os_chat_settings_t){0};
}

void os_chat_cancel(void)
{
    if (app_is_chat()) {
        app_hold();
        clear();
        app_release();
    }
}

bool os_chat_select(unsigned profile)
{
    if (!app_is_chat())
        return false;
    os_chat_cancel();
    selected = profile;
    shown = (os_chat_settings_t){0};
    return profile < OS_CHAT_PROFILES;
}

os_chat_state_t os_chat_read(char *out, unsigned capacity)
{
    if (!app_is_chat())
        return OS_CHAT_IDLE;
    if (out && capacity) {
        size_t n = answer ? strnlen(answer, capacity - 1) : 0;
        while (n && (answer[n] & 0xc0) == 0x80)
            --n;
        if (n)
            memcpy(out, answer, n);
        out[n] = 0;
    }
    return state;
}

static bool stopped(void)
{
    return cancelled;
}

/* As in the release: up to 20 s for the link, offline once it has failed
 * for a second. The facts come from svc/system.c's small heap. */
static bool online(void)
{
    wifi_facts_t *facts = malloc(sizeof *facts);
    if (!facts)
        return false;
    bool ok = false;
    for (unsigned i = 0; i < 200 && !cancelled; ++i) {
        facts->version = 0;
        wifi_facts(facts);
        ok = facts->state == RADIO_ONLINE;
        if (ok || (i > 10 && facts->state == RADIO_FAILED))
            break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    free(facts);
    return ok;
}

/* The body and the fields go out inside svc_http_open. Only then are the
 * request and the key's field wiped, and the request's memory becomes the
 * reader. The field lives on the worker's stack, not in static memory. */
static os_chat_state_t post(request_t *r)
{
    const char *fields[3] = {"Content-Type: application/json", NULL, NULL};
    char field[sizeof "Authorization: " + sizeof r->profile.authorization];
    if (r->profile.settings.key) {
        snprintf(field, sizeof field, "Authorization: %s", r->profile.authorization);
        fields[1] = field;
    }
    svc_request_t rq = {.post = true, .url = r->profile.settings.url, .fields = fields,
                        .body = r->body, .body_size = strlen(r->body), .timeout = DEADLINE,
                        .deadline = s3_fiber_now() + DEADLINE, .limited = true, .stop = stopped};
    svc_http_t h;
    int e = svc_http_open(&h, &rq);
    wipe(field, sizeof field);
    wipe(r, sizeof *r);
    os_chat_state_t result = OS_CHAT_FAILED;
    if (e || cancelled)
        goto end;
    if (h.status == 401 || h.status == 403) {
        result = OS_CHAT_AUTH;
        goto end;
    }
    if (h.status == 429 || h.length > CHAT_WIRE) {
        result = OS_CHAT_LIMIT;
        goto end;
    }
    /* No length is normal: a streamed answer is chunked. */
    if (h.status != 200)
        goto end;
    while (!cancelled) {
        char bytes[256];
        int n = svc_http_read(&h, bytes, sizeof bytes);
        if (n < 0)
            break;
        if (!n) {
            result = chat_end(&r->reader);
            break;
        }
        unsigned before = r->reader.used;
        os_chat_state_t next = chat_feed(&r->reader, bytes, (size_t)n);
        if (r->reader.used != before) {
            if (answer)
                memcpy(answer + before, r->reader.reply + before, r->reader.used - before + 1);
            keyboard_wake();
        }
        if (next != OS_CHAT_LOADING) {
            result = next;
            break;
        }
    }
end:
    svc_http_close(&h);
    return result;
}

static void worker(void *arg)
{
    request_t *r = arg;
    wifi_hold();
    os_chat_state_t result = online() ? post(r) : OS_CHAT_OFFLINE;
    wifi_release();
    wipe(r, sizeof *r);
    if (!cancelled)
        state = result;
    busy = false;
    worker_task = NULL;
    keyboard_wake();
    vTaskDelete(NULL);
}

static os_chat_state_t send_copy(const os_chat_message_t *messages, unsigned count)
{
    if (busy)
        return OS_CHAT_BUSY;
    clear();
    request_t *r = &request;
    os_chat_state_t error = OS_CHAT_FAILED;
    if (!load(r) || (shown.url[0] && (strcmp(shown.url, r->profile.settings.url) ||
                                      strcmp(shown.model, r->profile.settings.model)))) {
        error = OS_CHAT_CONFIG;
    } else if (!chat_body(r->body, r->profile.settings.model, messages, count)) {
        error = OS_CHAT_LIMIT;
    } else if (!settings_current()->wifi) {
        error = OS_CHAT_OFFLINE;
    } else {
        wipe(reply, sizeof reply);
        answer = reply;
        cancelled = false;
        busy = true;
        state = OS_CHAT_LOADING;
        if (xTaskCreatePinnedToCore(worker, "chat", TASK_STACK, r, 3, &worker_task, 0) == pdPASS)
            return OS_CHAT_LOADING;
        busy = false;
        clear();
    }
    wipe(r, sizeof *r);
    return error;
}

os_chat_state_t os_chat_send(const os_chat_message_t *messages, unsigned count)
{
    if (!app_is_chat())
        return OS_CHAT_FAILED;
    app_hold();
    os_chat_state_t result = send_copy(messages, count);
    app_release();
    return result;
}
