/* GET over HTTPS, in the caller's task. */
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "task.h"

enum { PIECE = 512, REDIRECTS = 5 };

static bool redirect(int status)
{
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

enum { FAILED = -1, TOO_LARGE = -2, TOO_LATE = -3 };

/* Gives the next step what is left of the time, at least 1 ms. False when nothing is left. */
static bool in_time(esp_http_client_handle_t c, int64_t end)
{
    int64_t left = end - esp_timer_get_time();
    esp_http_client_set_timeout_ms(c, left > 1000 ? (int)(left / 1000) : 1);
    return left > 0;
}

/* Opens the file, following redirects. Returns the HTTP status or one of the negative numbers. */
static int reach(esp_http_client_handle_t c, uint32_t limit, int64_t end)
{
    for (int i = 0; i <= REDIRECTS; i++) {
        if (!in_time(c, end))
            return TOO_LATE;
        if (esp_http_client_open(c, 0) != ESP_OK)
            return in_time(c, end) ? FAILED : TOO_LATE;
        if (!in_time(c, end))
            return TOO_LATE;
        int64_t length = esp_http_client_fetch_headers(c);
        int status = esp_http_client_get_status_code(c);
        if (length > (int64_t)limit)
            return TOO_LARGE;
        if (length < 0)
            return in_time(c, end) ? FAILED : TOO_LATE;
        if (!redirect(status))
            return status;
        /* Refuses anything but https://. */
        if (esp_http_client_set_redirection(c) != ESP_OK ||
            esp_http_client_flush_response(c, NULL) != ESP_OK)
            return FAILED;
    }
    return FAILED;
}

download_result_t download(const char *url, uint32_t limit, uint32_t seconds,
                           download_piece_t *piece, void *context)
{
    if (!radio_room(NEED_TLS))
        return DOWNLOAD_NO_MEMORY;
    int64_t end = esp_timer_get_time() + (int64_t)seconds * 1000000;
    esp_http_client_config_t config = {
        .url = url,
        .user_agent = "CardOS",
        .timeout_ms = (int)seconds * 1000,
        .disable_auto_redirect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t c = esp_http_client_init(&config);
    if (!c)
        return DOWNLOAD_NO_MEMORY;
    download_result_t result = DOWNLOAD_FAILED;
    int status = reach(c, limit, end);
    if (status == TOO_LARGE)
        result = DOWNLOAD_TOO_LARGE;
    else if (status == TOO_LATE)
        result = DOWNLOAD_TIMEOUT;
    else if (status == 404)
        result = DOWNLOAD_NOT_FOUND;
    else if (status == 200)
        result = DOWNLOAD_DONE;

    uint8_t bytes[PIECE];
    uint32_t total = 0;
    while (result == DOWNLOAD_DONE) {
        in_time(c, end);
        int n = esp_http_client_read(c, (char *)bytes, sizeof bytes);
        if (n < 0 || (n == 0 && !esp_http_client_is_complete_data_received(c)))
            result = esp_timer_get_time() >= end ? DOWNLOAD_TIMEOUT : DOWNLOAD_FAILED;
        else if (n == 0)
            break;
        else if ((total += (uint32_t)n) > limit)
            result = DOWNLOAD_TOO_LARGE;
        else if (!piece(context, bytes, (size_t)n))
            result = DOWNLOAD_STOPPED;
    }
    esp_http_client_cleanup(c);
    return result;
}
