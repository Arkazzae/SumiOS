/* os_http exists only in the native build. Here an app that calls it opens and gets the refusal it
 * would get from an owner who did not agree. */
#include "sumios/http.h"

int os_http(const os_http_t *request)
{
    (void)request;
    return OS_DENIED;
}

int os_http_stream(const os_http_t *request, size_t max_bytes)
{
    (void)max_bytes;
    return os_http(request);
}

int os_http_read(void *out, size_t capacity, os_http_meta_t *meta)
{
    (void)out;
    (void)capacity;
    (void)meta;
    return OS_DENIED;
}

bool os_account(const char *field, char *out, size_t capacity)
{
    (void)field;
    if (out && capacity)
        out[0] = 0;
    return false;
}
