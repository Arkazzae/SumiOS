/* A separate, low-priority HTTPS client. Never use a station address, auto-redirect or
 * retain an app pointer. Only an archive thumbnail may redirect, with a fresh TLS session. */
#include "album.h"
#include "album_jpeg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "radio/radio.h"

typedef struct {
    char location[ALBUM_URL];
    bool invalid;
    bool (*current)(void);
    int64_t end;
    uint8_t *image;
    size_t size;
    album_search_t search;
} request_t;

static esp_err_t header(esp_http_client_event_t *event)
{
    request_t *r = event->user_data;
    if (event->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(event->header_key, "Location")) {
        if (*r->location || !album_redirect(event->header_value))
            r->invalid = true;
        else
            strcpy(r->location, event->header_value);
    }
    return ESP_OK;
}

static bool active(const request_t *r)
{
    return r->current() && esp_timer_get_time() < r->end;
}

static bool read_body(request_t *r, esp_http_client_handle_t c, bool search, int64_t length)
{
    if (!search) {
        if (length <= 0 || length > ALBUM_MAX || !radio_room((size_t)length))
            return false;
        r->image = malloc((size_t)length);
        if (!r->image)
            return false;
    }
    uint8_t part[512];
    size_t total = 0;
    while (active(r)) {
        int n = esp_http_client_read(c, (char *)part, sizeof part);
        if (n <= 0)
            return !search && n == 0 && r->size == length &&
                   esp_http_client_is_complete_data_received(c);
        total += (size_t)n;
        if (search) {
            if (total > 16384)
                return false;
            if (!album_feed(&r->search, part, (size_t)n))
                return *r->search.group != 0;
        } else {
            if (total > length)
                return false;
            memcpy(r->image + r->size, part, (size_t)n);
            r->size = total;
        }
    }
    return false;
}

static bool get(request_t *r, char *url, bool search)
{
    for (int i = 0; i < 5 && active(r) && radio_room(RADIO_NEED_TLS); i++) {
        r->location[0] = 0;
        esp_http_client_config_t cfg = {
            .url = url,
            .user_agent = "SumiOS/1.1.0 ( https://github.com/Arkazzae/SumiOS )",
            .timeout_ms = 4500,
            .buffer_size_tx = 1024,
            .disable_auto_redirect = true,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .event_handler = header,
            .user_data = r,
        };
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        if (!c)
            return false;
        bool ok = false, redirect = false;
        if (esp_http_client_open(c, 0) == ESP_OK && active(r)) {
            int64_t length = esp_http_client_fetch_headers(c);
            int status = esp_http_client_get_status_code(c);
            if (length >= 0 && status == 200)
                ok = read_body(r, c, search, length);
            else if (!search && length >= 0 && !r->invalid && *r->location)
                redirect = status == 301 || status == 302 || status == 303 ||
                           status == 307 || status == 308;
        }
        esp_http_client_cleanup(c);
        if (!redirect)
            return ok;
        strcpy(url, r->location);
    }
    return false;
}

uint16_t *album_fetch(char url[ALBUM_URL], bool (*current)(void))
{
    request_t *r = calloc(1, sizeof *r);
    if (!r)
        return NULL;
    album_start(&r->search);
    r->current = current;
    r->end = esp_timer_get_time() + 20000000;
    bool ok = get(r, url, true);
    if (ok) {
        snprintf(url, ALBUM_URL, "https://coverartarchive.org/release-group/%s/front-250",
                 r->search.group);
        ok = get(r, url, false) && active(r);
    }
    /* The largest TLS allocations are gone before the RGB image is needed. */
    uint16_t *pixels = ok && radio_room(ALBUM_PIXELS) ? malloc(ALBUM_PIXELS) : NULL;
    if (pixels && !album_jpeg(r->image, r->size, pixels)) {
        free(pixels);
        pixels = NULL;
    }
    free(r->image);
    free(r);
    return pixels;
}
