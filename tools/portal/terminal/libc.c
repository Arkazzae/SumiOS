/* Only the C library calls used by the Terminal shell. No filesystem or WASI runtime. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int strcmp(const char *s, const char *t)
{
    return strncmp(s, t, (size_t)-1);
}

char *strcpy(char *dst, const char *src)
{
    return memcpy(dst, src, strlen(src) + 1);
}

char *strstr(const char *s, const char *pattern)
{
    size_t n = strlen(pattern);
    while (*s && strncmp(s, pattern, n))
        s++;
    return *s || !n ? (char *)s : NULL;
}

size_t strspn(const char *s, const char *set)
{
    size_t n = 0;
    while (s[n] && strchr(set, s[n]))
        n++;
    return n;
}

size_t strcspn(const char *s, const char *set)
{
    size_t n = 0;
    while (s[n] && !strchr(set, s[n]))
        n++;
    return n;
}

/* line_count has already checked that the input is one to nine decimal digits. */
unsigned long strtoul(const char *s, char **end, int base)
{
    unsigned long n = 0;
    while (*s >= '0' && *s <= '9')
        n = n * base + *s++ - '0';
    if (end)
        *end = (char *)s;
    return n;
}

/* Strings, characters and decimal integers, optionally left padded. */
int snprintf(char *dst, size_t size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    size_t n = 0;
    for (const char *p = format; *p; p++) {
        char buf[12], *digits = buf + sizeof buf;
        const char *value = p;
        size_t len = 1, width = 0;
        char pad = ' ';
        if (*p == '%') {
            p++;
            if (*p == '0')
                pad = '0';
            while (*p >= '0' && *p <= '9')
                width = width * 10 + *p++ - '0';
            if (*p == 's') {
                value = va_arg(args, const char *);
                len = strlen(value);
            } else if (*p == 'c') {
                buf[0] = (char)va_arg(args, int);
                value = buf;
            } else {
                unsigned long number;
                if (*p == 'l' && p[1] == 'u') {
                    p++;
                    number = va_arg(args, unsigned long);
                } else if (*p == 'd') {
                    number = (unsigned)va_arg(args, int);
                } else {
                    __builtin_trap();
                }
                do {
                    *--digits = (char)('0' + number % 10);
                } while (number /= 10);
                value = digits;
                len = (size_t)(buf + sizeof buf - digits);
            }
        }
        while (width > len) {
            if (n + 1 < size)
                dst[n] = pad;
            n++;
            width--;
        }
        if (n + 1 < size)
            memcpy(dst + n, value, len < size - n ? len : size - n - 1);
        n += len;
    }
    va_end(args);
    if (size)
        dst[n < size ? n : size - 1] = 0;
    return (int)n;
}
