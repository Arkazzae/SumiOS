#pragma once
#include "scene.h"

/* How long an answer has been awaited. Most come before anything has to be said. */
typedef struct {
    int64_t since;
} wait_t;
static inline bool unsaid(wait_t *w, int status, int64_t now)
{
    if (status != OS_PENDING)
        w->since = 0;
    else if (!w->since)
        w->since = now;
    return w->since && now - w->since < UNSAID;
}
/* When to look for the answer again, `every` so often and in time for the word. */
static inline int64_t look_again(const wait_t *w, int64_t now, int64_t every)
{
    int64_t word = w->since + UNSAID;
    return now < word && word < now + every ? word : now + every;
}

static inline const char *reason(int result)
{
    switch (result) {
    case OS_PENDING:
        return T(LOADING);
    case OS_UNCONFIGURED:
        return T(NEEDS_SETUP);
    case OS_OFFLINE:
        return T(OFFLINE);
    case OS_DENIED:
        return T(DENIED);
    case OS_TOO_LARGE:
        return T(LIMIT);
    case OS_IN_USE:
        return T(BUSY);
    case OS_CHANGED:
        return T(CHANGED);
    default:
        return T(LINK_FAIL);
    }
}
static inline int ask(const char *action, const char *query, size_t capacity)
{
    return os_request(action, query, strlen(query), capacity - 1);
}
static inline int answer(char *buffer, size_t cap)
{
    int result = os_response(buffer, cap - 1);
    if (result < 0)
        return result;
    buffer[result] = 0;
    return valid_utf8(buffer, result) ? result : OS_FAILED_REQUEST;
}
/* Lists are newline-separated records with a fixed number of UTF-8 fields.
 * Validate the entire reply before replacing a usable list. */
static inline int records(const char *p, int columns, int max)
{
    int count = 0;
    while (*p) {
        int n = 1;
        while (*p && *p != '\n') {
            if (*p == '\r')
                return -1;
            n += *p++ == '\t';
        }
        if (n != columns || ++count > max)
            return -1;
        if (*p)
            p++;
    }
    return count;
}
static inline void split(char *p, char **into, int count, int columns)
{
    for (int row = 0; row < count; row++) {
        char *line = strsep(&p, "\n");
        for (int i = 0; i < columns; i++)
            *into++ = strsep(&line, "\t");
    }
}
static inline void toast(gfx_surface_t *s, const char *text)
{
    box(s, 4, 103, 232, 29, 9, 0x263346);
    C(120, 123, text, SmallB, WHITE);
}
