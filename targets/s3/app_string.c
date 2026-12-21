/* C runtime support in the freestanding build. */
#ifndef HOST
#include <stdint.h>
#include <stddef.h>

/* Xtensa GCC's libm calls this on domain errors. A single foreground
 * thread owns the floating point registers and the error word. */
int *__errno(void)
{
    static int value;
    return &value;
}

#ifdef S3_BOOT_APPS
#include <ctype.h>
#include "decimal.h"
char *strcpy(char *dst, const char *src)
{
    char *start = dst;
    while ((*dst++ = *src++)) {}
    return start;
}

char *strcat(char *dst, const char *src)
{
    char *end = dst;
    while (*end)
        ++end;
    strcpy(end, src);
    return dst;
}

int atoi(const char *text)
{
    return (int)s3_strtol(text, NULL, 10);
}
#endif

int abs(int n)
{
    return n < 0 ? -n : n;
}

void *memmove(void *dst, const void *src, size_t n)
{
    unsigned char *p = dst;
    const unsigned char *q = src;
    if ((uintptr_t)p < (uintptr_t)q) {
        while (n--)
            *p++ = *q++;
    } else {
        while (n) {
            --n;
            p[n] = q[n];
        }
    }
    return dst;
}

void *memchr(const void *src, int value, size_t n)
{
    const unsigned char *p = src;
    for (size_t i = 0; i < n; ++i)
        if (p[i] == (unsigned char)value)
            return (void *)(p + i);
    return NULL;
}

char *strchr(const char *s, int c)
{
    do {
        if (*s == (char)c)
            return (char *)s;
    } while (*s++);
    return NULL;
}

char *strrchr(const char *s, int c)
{
    char *last = NULL;
    do {
        if (*s == (char)c)
            last = (char *)s;
    } while (*s++);
    return last;
}

int strcmp(const char *s, const char *t)
{
    while (*s && *s == *t) {
        ++s;
        ++t;
    }
    return (unsigned char)*s - (unsigned char)*t;
}

int strncmp(const char *s, const char *t, size_t n)
{
    while (n--) {
        if (*s != *t || !*s)
            return (unsigned char)*s - (unsigned char)*t;
        ++s;
        ++t;
    }
    return 0;
}

size_t strnlen(const char *s, size_t n)
{
    size_t i = 0;
    while (i < n && s[i])
        ++i;
    return i;
}

size_t strspn(const char *s, const char *set)
{
    size_t i = 0;
    while (s[i] && strchr(set, s[i]))
        ++i;
    return i;
}

size_t strcspn(const char *s, const char *set)
{
    size_t i = 0;
    while (s[i] && !strchr(set, s[i]))
        ++i;
    return i;
}

int strncasecmp(const char *a, const char *b, size_t n)
{
    while (n--) {
        unsigned char x = *a++, y = *b++;
        if (x >= 'A' && x <= 'Z')
            x += 'a' - 'A';
        if (y >= 'A' && y <= 'Z')
            y += 'a' - 'A';
        if (!x || x != y)
            return (int)x - y;
    }
    return 0;
}

int strcasecmp(const char *a, const char *b)
{
    return strncasecmp(a, b, (size_t)-1);
}

char *strstr(const char *s, const char *pattern)
{
    size_t n = strnlen(pattern, (size_t)-1);
    for (; *s; ++s)
        if (!strncmp(s, pattern, n))
            return (char *)s;
    return n ? NULL : (char *)s;
}

/* At most n bytes of src, then the terminator. */
char *strncat(char *dst, const char *src, size_t n)
{
    char *end = dst;
    while (*end)
        ++end;
    while (n-- && *src)
        *end++ = *src++;
    *end = 0;
    return dst;
}

char *strpbrk(const char *s, const char *set)
{
    s += strcspn(s, set);
    return *s ? (char *)s : NULL;
}

char *strsep(char **cursor, const char *set)
{
    char *start = *cursor;
    if (!start)
        return NULL;
    char *end = strpbrk(start, set);
    if (end)
        *end++ = 0;
    *cursor = end;
    return start;
}

/* The C locale's classes as newlib's <ctype.h> macros read them: entry 0
 * is EOF, entry c + 1 is the byte c. Bytes above 127 are in no class. The
 * desktop build on another C library has its own. */
#ifdef __NEWLIB__
#define CLASS(from, to, bits) [(from) + 1 ... (to) + 1] = (bits)
const char _ctype_[1 + 256] = {
    CLASS(0, '\t' - 1, _C), CLASS('\t', '\r', _C | _S), CLASS('\r' + 1, 31, _C),
    CLASS(' ', ' ', _S | _B), CLASS('!', '/', _P), CLASS('0', '9', _N), CLASS(':', '@', _P),
    CLASS('A', 'F', _U | _X), CLASS('G', 'Z', _U), CLASS('[', '`', _P),
    CLASS('a', 'f', _L | _X), CLASS('g', 'z', _L), CLASS('{', '~', _P), CLASS(127, 127, _C),
};
#undef CLASS
#endif
#endif
