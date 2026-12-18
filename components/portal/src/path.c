#include "portal/path.h"

#include <stdint.h>
#include <string.h>

#include "utf8.h"

bool portal_path_ok(const char *path, size_t size)
{
    const uint8_t *p = (const uint8_t *)path;
    if (!p || !size || size > PORTAL_PATH_MAX || p[0] != '/')
        return false;
    if (size == 1)
        return true;
    if (p[size - 1] == '/')
        return false;
    size_t start = 1; /* Of the segment being read. */
    for (size_t i = 1; i <= size;) {
        if (i == size || p[i] == '/') {
            size_t n = i - start;
            bool dots = p[start] == '.' && (n == 1 || (n == 2 && p[start + 1] == '.'));
            if (!n || dots)
                return false;
            start = ++i;
            continue;
        }
        uint32_t c;
        size_t bad, len = utf8_next(p + i, size - i, &c, &bad);
        if (!len || c < 0x20 || (c >= 0x7f && c <= 0x9f) || c == '\\')
            return false;
        i += len;
    }
    return true;
}

static uint8_t lower(uint8_t c)
{
    return c >= 'A' && c <= 'Z' ? (uint8_t)(c + 32) : c;
}

bool portal_vpn_root(const char *name, size_t size)
{
    const char *slash = memchr(name, '/', size);
    size_t n = slash ? (size_t)(slash - name) : size;
    while (n && (name[n - 1] == '.' || name[n - 1] == ' '))
        n--;
    if (n < 3 || lower(name[0]) != 'v' || lower(name[1]) != 'p' || lower(name[2]) != 'n')
        return false;
    if (n == 3)
        return true;
    if (n < 5 || n > 8 || name[3] != '~')
        return false;
    for (size_t i = 4; i < n; i++)
        if (name[i] < '0' || name[i] > '9')
            return false;
    return true;
}

bool portal_path_owned(const char *path, size_t size)
{
    const uint8_t *p = (const uint8_t *)path;
    if (size <= 1 || portal_vpn_root(path + 1, size - 1))
        return true;
    const uint8_t *slash = memchr(p + 1, '/', size - 1);
    size_t n = slash ? (size_t)(slash - p) - 1 : size - 1;
    const uint8_t *name = p + 1;
    /* The card takes "sumios-test. " for "sumios-test". */
    while (n && (name[n - 1] == '.' || name[n - 1] == ' '))
        n--;
    static const char own[] = "sumios";
    size_t k = 0;
    while (k < n && k < sizeof own - 1 && lower(name[k]) == (uint8_t)own[k])
        k++;
    if (k == sizeof own - 1)
        return true;
    for (size_t i = 0; i + 1 < n; i++)
        if (name[i] == '~' && name[i + 1] >= '0' && name[i + 1] <= '9')
            return true;
    return false;
}

static int hex_value(uint8_t c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static portal_query_t decode(const uint8_t *v, size_t n, char *out, size_t out_size, size_t *size)
{
    size_t len = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = v[i];
        if (c == '%') {
            if (i + 2 >= n)
                return PORTAL_QUERY_BAD;
            int hi = hex_value(v[i + 1]), lo = hex_value(v[i + 2]);
            if (hi < 0 || lo < 0)
                return PORTAL_QUERY_BAD;
            c = (uint8_t)(hi << 4 | lo);
            i += 2;
        } else if (c == '+') {
            c = ' ';
        }
        if (!c || len + 1 >= out_size)
            return PORTAL_QUERY_BAD;
        out[len++] = (char)c;
    }
    if (!out_size)
        return PORTAL_QUERY_BAD;
    out[len] = 0;
    *size = len;
    return PORTAL_QUERY_OK;
}

portal_query_t portal_query(const char *query, size_t query_size, const char *name, char *out,
                            size_t out_size, size_t *size)
{
    const uint8_t *q = (const uint8_t *)query;
    size_t name_size = strlen(name);
    const uint8_t *value = NULL;
    size_t value_size = 0;
    for (size_t at = 0; q && at < query_size;) {
        const uint8_t *amp = memchr(q + at, '&', query_size - at);
        size_t end = amp ? (size_t)(amp - q) : query_size;
        const uint8_t *eq = memchr(q + at, '=', end - at);
        size_t key_end = eq ? (size_t)(eq - q) : end;
        if (key_end - at == name_size && !memcmp(q + at, name, name_size)) {
            /* Two of one name could be read one way here and another way elsewhere. */
            if (value)
                return PORTAL_QUERY_BAD;
            value = eq ? eq + 1 : q + end;
            value_size = eq ? end - key_end - 1 : 0;
        }
        at = end + 1;
    }
    if (!value)
        return PORTAL_QUERY_MISSING;
    return decode(value, value_size, out, out_size, size);
}
