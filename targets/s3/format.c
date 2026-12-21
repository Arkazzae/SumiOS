#include "format.h"
#include "decimal.h"
#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    char *data;
    size_t size, used;
} output_t;

static void put(output_t *out, char c)
{
    if (out->used + 1 < out->size)
        out->data[out->used] = c;
    ++out->used;
}

int s3_vsnprintf(char *out, size_t capacity, const char *format, va_list list)
{
    output_t o = {out, capacity, 0};
    va_list args;
    va_copy(args, list);
    int result = -1;
    while (*format) {
        char ch = *format++;
        if (ch != '%') {
            put(&o, ch);
            continue;
        }
        ch = *format++;
        if (ch == '%') {
            put(&o, ch);
            continue;
        }
        bool zero = ch == '0';
        unsigned width = 0;
        while (ch >= '0' && ch <= '9') {
            width = width * 10 + ch - '0';
            if (width > 255)
                goto done;
            ch = *format++;
        }
        int precision = -1;
        if (ch == '.') {
            ch = *format++;
            if (ch == '*') {
                precision = va_arg(args, int);
                ch = *format++;
            } else {
                precision = 0;
                while (ch >= '0' && ch <= '9') {
                    precision = precision * 10 + ch - '0';
                    if (precision > 65535)
                        goto done;
                    ch = *format++;
                }
            }
        }
        bool wide = ch == 'l';
        if (wide)
            ch = *format++;
        char number[32];
        const char *data = number;
        unsigned length = 0;
        if (ch == 's' && !wide) {
            data = va_arg(args, const char *);
            while ((precision < 0 || length < (unsigned)precision) && data[length])
                ++length;
        } else if (ch == 'c' && !wide) {
            number[length++] = (char)va_arg(args, int);
        } else if ((ch == 'e' || ch == 'g') && !wide) {
            int n = s3_decimal(number, va_arg(args, double), ch, precision < 0 ? 6 : precision);
            if (n < 0)
                goto done;
            length = n;
        } else {
            unsigned value;
            bool negative = false;
            if (ch == 'd' || ch == 'i') {
                int n = wide ? (int32_t)va_arg(args, long) : va_arg(args, int);
                negative = n < 0;
                value = negative ? 0u - (unsigned)n : (unsigned)n;
            } else if (ch == 'u' || ch == 'x' || ch == 'X') {
                value = wide ? (uint32_t)va_arg(args, unsigned long) : va_arg(args, unsigned);
            } else {
                goto done;
            }
            unsigned base = ch == 'x' || ch == 'X' ? 16 : 10;
            const char *digits = ch == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            char *p = number + sizeof number;
            do {
                *--p = digits[value % base];
                value /= base;
            } while (value);
            if (negative)
                *--p = '-';
            data = p;
            length = (unsigned)(number + sizeof number - p);
        }
        if (zero && length && *data == '-' && width > length) {
            put(&o, *data++);
            --length;
            --width;
        }
        while (width > length) {
            put(&o, zero ? '0' : ' ');
            --width;
        }
        for (unsigned i = 0; i < length; ++i)
            put(&o, data[i]);
    }
    if (o.used <= INT_MAX)
        result = o.used;
done:
    va_end(args);
    if (capacity)
        out[o.used < capacity ? o.used : capacity - 1] = 0;
    return result;
}

int s3_snprintf(char *out, size_t capacity, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int result = s3_vsnprintf(out, capacity, format, args);
    va_end(args);
    return result;
}
