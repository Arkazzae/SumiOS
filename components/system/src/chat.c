/* One request at a time. Only the worker touches its HTTP handle. On cancel,
 * detach the answer immediately and keep the slot busy until cleanup finishes. */
#include "chat_wire.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "board/keyboard.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "files.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "radio/radio.h"
#include "system/services.h"
#include "system/settings.h"

typedef struct {
    chat_profile_t profile;
    union {
        char config[CHAT_CONFIG];
        char body[CHAT_BODY];
        chat_reader_t reader;
    };
} request_t;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static atomic_bool cancelled;
static bool busy;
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

static void discard(request_t *r)
{
    if (r) {
        wipe(r, sizeof *r);
        free(r);
    }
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
    app_hold();
    request_t *r = malloc(sizeof *r);
    bool ok = r && load(r);
    shown = ok ? r->profile.settings : (os_chat_settings_t){0};
    *out = shown;
    discard(r);
    app_release();
    return ok;
}

static void clear(void)
{
    taskENTER_CRITICAL(&lock);
    atomic_store(&cancelled, true);
    char *old = answer;
    answer = NULL;
    state = OS_CHAT_IDLE;
    taskEXIT_CRITICAL(&lock);
    if (old) {
        wipe(old, OS_CHAT_REPLY);
        free(old);
    }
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
    taskENTER_CRITICAL(&lock);
    os_chat_state_t current = state;
    if (out && capacity) {
        size_t n = answer ? strnlen(answer, capacity - 1) : 0;
        while (n && (answer[n] & 0xc0) == 0x80)
            --n;
        if (n)
            memcpy(out, answer, n);
        out[n] = 0;
    }
    taskEXIT_CRITICAL(&lock);
    return current;
}

static bool online(void)
{
    wifi_facts_t *facts = malloc(sizeof *facts);
    if (!facts)
        return false;
    bool ok = false;
    for (unsigned i = 0; i < 200 && !atomic_load(&cancelled); ++i) {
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

static bool active(int64_t deadline)
{
    return !atomic_load(&cancelled) && esp_timer_get_time() < deadline;
}

static os_chat_state_t exchange(request_t *r, esp_http_client_handle_t c)
{
    int64_t deadline = esp_timer_get_time() + 90000000;
    int len = (int)strlen(r->body);
    /* Use the manual open/write/read interface. Never retry auth or follow Location. */
    if (esp_http_client_set_header(c, "Content-Type", "application/json") != ESP_OK ||
        (r->profile.settings.key &&
         esp_http_client_set_header(c, "Authorization", r->profile.authorization) != ESP_OK) ||
        !active(deadline) || esp_http_client_open(c, len) != ESP_OK || !active(deadline) ||
        esp_http_client_write(c, r->body, len) != len)
        return OS_CHAT_FAILED;

    wipe(r, sizeof *r);
    /* IDF retains the parser across header timeouts. Its headers-complete callback
     * sets status and content length even if earlier reads timed out. */
    esp_http_client_set_timeout_ms(c, 1500);
    int64_t length;
    do {
        if (!active(deadline))
            return OS_CHAT_FAILED;
        length = esp_http_client_fetch_headers(c);
    } while (length == -ESP_ERR_HTTP_EAGAIN);
    int status = esp_http_client_get_status_code(c);
    if (status == 401 || status == 403)
        return OS_CHAT_AUTH;
    if (status == 429 || length > CHAT_WIRE)
        return OS_CHAT_LIMIT;
    if (status != 200 || length < 0)
        return OS_CHAT_FAILED;

    esp_http_client_set_timeout_ms(c, 300);
    while (active(deadline)) {
        char bytes[256];
        int n = esp_http_client_read(c, bytes, sizeof bytes);
        if (n == -ESP_ERR_HTTP_EAGAIN)
            continue;
        if (n <= 0)
            return n == 0 && esp_http_client_is_complete_data_received(c)
                       ? chat_end(&r->reader) : OS_CHAT_FAILED;
        unsigned before = r->reader.used;
        os_chat_state_t result = chat_feed(&r->reader, bytes, n);
        if (r->reader.used != before) {
            taskENTER_CRITICAL(&lock);
            if (answer)
                memcpy(answer + before, r->reader.reply + before, r->reader.used - before + 1);
            taskEXIT_CRITICAL(&lock);
            keyboard_wake();
        }
        if (result != OS_CHAT_LOADING)
            return result;
    }
    return OS_CHAT_FAILED;
}

static os_chat_state_t post(request_t *r)
{
    bool tls = !strncmp(r->profile.settings.url, "https://", 8);
    if (!radio_room(tls ? RADIO_NEED_TLS : 8192) || atomic_load(&cancelled))
        return OS_CHAT_FAILED;
    esp_http_client_config_t config = {
        .url = r->profile.settings.url,
        .user_agent = "SumiOS",
        .method = HTTP_METHOD_POST,
        .timeout_ms = 8000,
        .disable_auto_redirect = true,
        .crt_bundle_attach = tls ? esp_crt_bundle_attach : NULL,
    };
    esp_http_client_handle_t c = esp_http_client_init(&config);
    if (!c)
        return OS_CHAT_FAILED;
    os_chat_state_t result = exchange(r, c);
    esp_http_client_cleanup(c);
    return result;
}

static void worker(void *arg)
{
    request_t *r = arg;
    wifi_hold();
    os_chat_state_t result = online() ? post(r) : OS_CHAT_OFFLINE;
    wifi_release();
    discard(r);
    taskENTER_CRITICAL(&lock);
    if (!atomic_load(&cancelled))
        state = result;
    busy = false;
    taskEXIT_CRITICAL(&lock);
    keyboard_wake();
    vTaskDelete(NULL);
}

static os_chat_state_t send_copy(const os_chat_message_t *messages, unsigned count)
{
    taskENTER_CRITICAL(&lock);
    bool running = busy;
    taskEXIT_CRITICAL(&lock);
    if (running)
        return OS_CHAT_BUSY;
    clear();
    request_t *r = malloc(sizeof *r);
    if (!r)
        return OS_CHAT_FAILED;
    os_chat_state_t error = OS_CHAT_FAILED;
    if (!load(r) || (shown.url[0] && (strcmp(shown.url, r->profile.settings.url) ||
                                      strcmp(shown.model, r->profile.settings.model)))) {
        error = OS_CHAT_CONFIG;
    } else if (!chat_body(r->body, r->profile.settings.model, messages, count)) {
        error = OS_CHAT_LIMIT;
    } else if (!settings_current()->wifi) {
        error = OS_CHAT_OFFLINE;
    } else if ((answer = calloc(1, OS_CHAT_REPLY))) {
        atomic_store(&cancelled, false);
        busy = true;
        state = OS_CHAT_LOADING;
        if (xTaskCreatePinnedToCore(worker, "chat", 9216, r, 3, NULL, 0) == pdPASS)
            return OS_CHAT_LOADING;
        busy = false;
        clear();
    }
    discard(r);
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
