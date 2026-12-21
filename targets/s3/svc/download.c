/* download() from components/radio/src/download.c on fibers: GET over
 * HTTPS with up to five HTTPS redirects inside one overall deadline. */
#include <string.h>
#include "radio/radio.h"
#include "svc.h"
#include "../fiber.h"

enum { PIECE = 512, REDIRECTS = 5 };

static bool redirect(int status)
{
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

static download_result_t failure(int e)
{
    if (e == SVC_TIMEOUT)
        return DOWNLOAD_TIMEOUT;
    return e == SVC_NO_ROOM ? DOWNLOAD_NO_MEMORY : DOWNLOAD_FAILED;
}

download_result_t download(const char *url, uint32_t limit, uint32_t seconds,
                           download_piece_t *piece, void *context)
{
    if (strncmp(url, "https://", 8) || !seconds || seconds > INT32_MAX / 1000)
        return DOWNLOAD_FAILED;
    svc_request_t rq = {.url = url, .timeout = seconds * 1000, .limited = true,
                        .deadline = s3_fiber_now() + seconds * 1000};
    svc_http_t h;
    int e = svc_http_open(&h, &rq);
    download_result_t result = DOWNLOAD_FAILED;
    for (int i = 0; !e; i++) {
        if (h.length > (int64_t)limit) {
            e = 1;
            result = DOWNLOAD_TOO_LARGE;
        } else if (!redirect(h.status)) {
            break;
        } else if (i == REDIRECTS) {
            e = 1;
        } else {
            e = svc_http_redirect(&h);
        }
    }
    if (e < 0)
        result = failure(e);
    else if (!e && h.status == 404)
        result = DOWNLOAD_NOT_FOUND;
    else if (!e && h.status == 200)
        result = DOWNLOAD_DONE;

    uint8_t bytes[PIECE];
    uint32_t total = 0;
    while (result == DOWNLOAD_DONE) {
        int n = svc_http_read(&h, bytes, sizeof bytes);
        if (n < 0)
            result = failure(n);
        else if (n == 0)
            break;
        else if ((total += (uint32_t)n) > limit)
            result = DOWNLOAD_TOO_LARGE;
        else if (!piece(context, bytes, (size_t)n))
            result = DOWNLOAD_STOPPED;
    }
    svc_http_close(&h);
    return result;
}
