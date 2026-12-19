/* Extra C routines used by apps/qr in the freestanding build. */
#ifndef HOST
#include <stdint.h>
#include <stddef.h>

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
#endif
