/* One asynchronous request for the foreground app. The system owns the TLS
 * connection and credentials. Only the server configured by the owner is used. */
#pragma once
#include <stddef.h>

enum {
    OS_PENDING = -1,
    OS_UNCONFIGURED = -2,
    OS_OFFLINE = -3,
    OS_DENIED = -4,
    OS_FAILED_REQUEST = -5,
    OS_TOO_LARGE = -6,
    OS_IN_USE = -7,
    OS_CHANGED = -8,
    OS_REQUEST_MAX = 9216,
    OS_RESPONSE_MAX = 20480,
};

/* The action is a short lowercase word. Input is copied. A negative result
 * other than OS_PENDING means the operation could not start. No automatic retries. */
int os_request(const char *action, const void *input, size_t length, size_t limit);
/* OS_PENDING, an error, or the number of bytes copied. No terminator is added.
 * Reading a completed result consumes it. */
int os_response(void *out, size_t capacity);
/* Discard even an incomplete answer. Also happens automatically at app exit. */
void os_cancel(void);
