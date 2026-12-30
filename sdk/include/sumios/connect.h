/* One asynchronous request for the foreground app. For the account services
 * (docker, ftp, github, mail, nami, news and ssh) the system owns the connection
 * and credentials and uses only servers configured by the owner.
 * The official toolkit app uses a separate diagnostics service. Other apps get OS_DENIED. */
#pragma once
#include <stddef.h>

enum {
    OS_PENDING = -1,
    OS_UNCONFIGURED = -2,
    OS_OFFLINE = -3,
    OS_DENIED = -4,
    OS_FAILED_REQUEST = -5,
    OS_TOO_LARGE = -6, /* Also for an action or input against the rules of os_request. */
    OS_IN_USE = -7,
    OS_CHANGED = -8,
    OS_REQUEST_MAX = 9216,
    OS_RESPONSE_MAX = 20480,
};

/* The action has 1 to 23 letters a-z. Input is copied: at most OS_REQUEST_MAX bytes, none of them
 * zero. `limit` is the longest answer to accept, 1 to OS_RESPONSE_MAX. A negative result other than
 * OS_PENDING means the operation could not start. No automatic retries. */
int os_request(const char *action, const void *input, size_t length, size_t limit);
/* OS_PENDING, an error, or the number of bytes copied. No terminator is added.
 * Reading a completed result consumes it. */
int os_response(void *out, size_t capacity);
/* Discard even an incomplete answer. Also happens automatically at app exit. */
void os_cancel(void);
