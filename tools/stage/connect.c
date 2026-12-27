#include "stage/internal.h"
#include "stage/stage.h"

#include <string.h>

static struct {
    char action[24], body[OS_REQUEST_MAX + 1], data[OS_RESPONSE_MAX];
    size_t length, limit;
    int result;
    bool pending, ready, connected, form;
} link;

void stage_services(bool connected)
{
    link.connected = connected;
}

void stage_account_form(bool there)
{
    link.form = there;
}

void stage_reply(const void *data, int length)
{
    stage_require(length <= OS_RESPONSE_MAX && (data || length <= 0), "invalid response fixture");
    if (length > 0)
        memcpy(link.data, data, length);
    link.result = length;
    link.ready = true;
}

void stage_reply_text(const char *data)
{
    stage_reply(data, (int)strlen(data));
}

const char *stage_request(const char **action, size_t *length)
{
    if (action)
        *action = link.action;
    if (length)
        *length = link.length;
    return link.body;
}

/* Direct services and the separate on-device Toolkit service. */
static bool has_service(void)
{
    static const char *const apps[] = {
        "docker", "ftp", "github", "mail", "nami", "news", "ssh", "toolkit"};
    for (size_t i = 0; i < sizeof apps / sizeof *apps; i++)
        if (stage_is(apps[i]))
            return true;
    return false;
}

int os_request(const char *action, const void *input, size_t length, size_t limit)
{
    if (!has_service())
        return OS_DENIED;
    if (link.pending || stage_http_busy())
        return OS_IN_USE;
    if (!action || !action[0] || strlen(action) >= sizeof link.action || length > OS_REQUEST_MAX ||
        limit > OS_RESPONSE_MAX || !limit || (!input && length))
        return OS_TOO_LARGE;
    if (stage_large())
        return OS_OFFLINE;
    strcpy(link.action, action);
    if (!strcmp(action, "settings")) /* The system closes the app for it. */
        return link.form ? OS_PENDING : OS_DENIED;
    link.length = length;
    if (length)
        memcpy(link.body, input, length);
    link.body[length] = 0;
    link.limit = limit;
    if (!link.ready && !link.connected)
        return OS_UNCONFIGURED;
    link.pending = true;
    return OS_PENDING;
}

int os_response(void *out, size_t cap)
{
    if (!link.pending)
        return OS_FAILED_REQUEST;
    if (!link.ready || link.result == OS_PENDING)
        return OS_PENDING;
    link.pending = link.ready = false;
    if (link.result > 0) {
        if (!out || (size_t)link.result > cap || (size_t)link.result > link.limit)
            return OS_TOO_LARGE;
        memcpy(out, link.data, link.result);
    }
    return link.result;
}

bool stage_link_busy(void)
{
    return link.pending;
}

bool stage_link_waits(void)
{
    return link.connected;
}

void os_cancel(void)
{
    stage_http_drop();
    if (link.pending)
        link.ready = false;
    link.pending = false;
}
