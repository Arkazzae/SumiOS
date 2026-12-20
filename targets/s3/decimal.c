/* Exact integer ratios for the Calculator's conversion to and from
 * binary64. No dependence on host floating-point intermediates or libc. */
#include "decimal.h"
#include <float.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

_Static_assert(sizeof(double) == 8 && DBL_MANT_DIG == 53 && DBL_MAX_EXP == 1024,
               "binary64 required");

static const char *spaces(const char *s)
{
    while (*s == ' ' || (*s >= '\t' && *s <= '\r'))
        ++s;
    return s;
}

static unsigned digit(char ch)
{
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    ch |= 32;
    return ch >= 'a' && ch <= 'z' ? (unsigned)(ch - 'a') + 10 : 36;
}

static int64_t integer(const char *s, char **end, int base, bool sign)
{
    if (end)
        *end = (char *)s;
    if (base && (base < 2 || base > 36))
        return 0;
    const char *p = spaces(s);
    bool negative = *p == '-';
    if (negative || *p == '+')
        ++p;
    if ((!base || base == 16) && *p == '0' && (p[1] | 32) == 'x' && digit(p[2]) < 16) {
        p += 2;
        base = 16;
    } else if (!base) {
        base = *p == '0' ? 8 : 10;
    }
    const char *start = p;
    uint64_t value = 0;
    uint32_t limit = sign ? (uint32_t)INT32_MAX + negative : UINT32_MAX;
    while (digit(*p) < (unsigned)base) {
        if (value <= limit)
            value = value * base + digit(*p);
        ++p;
    }
    if (end && p != start)
        *end = (char *)p;
    if (value > limit)
        return sign && negative ? -(int64_t)limit : (int64_t)limit;
    return negative ? -(int64_t)value : (int64_t)value;
}

long s3_strtol(const char *s, char **end, int base)
{
    return (long)integer(s, end, base, true);
}

unsigned long s3_strtoul(const char *s, char **end, int base)
{
    return (uint32_t)integer(s, end, base, false);
}

/* Binary64 rounding boundaries terminate within 768 significant decimal
 * digits (a 54-bit integer times at most 5^1075). Retain 800 plus a sticky
 * bit. The largest denominator is 10^(324+799), under 3731 bits. */
enum { KEEP = 800, WORDS = 120 };
typedef struct {
    uint32_t word[WORDS];
    unsigned count;
} big_t;

static void multiply(big_t *a, uint32_t factor, uint32_t carry)
{
    for (unsigned i = 0; i < a->count; ++i) {
        uint64_t v = (uint64_t)a->word[i] * factor + carry;
        a->word[i] = v;
        carry = v >> 32;
    }
    if (carry)
        a->word[a->count++] = carry;
}

static void scale2(big_t *a, unsigned bits)
{
    while (bits >= 31) {
        multiply(a, 1u << 31, 0);
        bits -= 31;
    }
    if (bits)
        multiply(a, 1u << bits, 0);
}

static void scale10(big_t *a, unsigned places)
{
    while (places >= 9) {
        multiply(a, 1000000000, 0);
        places -= 9;
    }
    uint32_t factor = 1;
    while (places--)
        factor *= 10;
    if (factor != 1)
        multiply(a, factor, 0);
}

static int compare(const big_t *a, const big_t *b)
{
    if (a->count != b->count)
        return a->count > b->count ? 1 : -1;
    for (unsigned i = a->count; i-- > 0;)
        if (a->word[i] != b->word[i])
            return a->word[i] > b->word[i] ? 1 : -1;
    return 0;
}

static void subtract(big_t *a, const big_t *b)
{
    uint32_t borrow = 0;
    for (unsigned i = 0; i < a->count; ++i) {
        uint64_t v = (uint64_t)a->word[i] - (i < b->count ? b->word[i] : 0) - borrow;
        a->word[i] = v;
        borrow = v >> 63;
    }
    while (a->count && !a->word[a->count - 1])
        --a->count;
}

static int bits(const big_t *a)
{
    return (int)a->count * 32 - __builtin_clz(a->word[a->count - 1]);
}

#define INF_BITS (UINT64_C(2047) << 52)
#define HIDDEN (UINT64_C(1) << 52)

static uint64_t binary(big_t *n, int scale, bool sticky)
{
    big_t d = {{1}, 1};
    if (scale > 0)
        scale10(n, scale);
    else
        scale10(&d, -scale);
    int power = bits(n) - bits(&d);
    if (power < 0)
        scale2(n, -power);
    else
        scale2(&d, power);
    if (compare(n, &d) < 0) {
        multiply(n, 2, 0);
        --power;
    }
    if (power > 1023)
        return INF_BITS;
    if (power < -1075)
        return 0;
    int precision = power < -1022 ? power + 1075 : 53;
    uint64_t q = 0;
    for (int i = 0; i < precision; ++i) {
        q <<= 1;
        if (compare(n, &d) >= 0) {
            subtract(n, &d);
            ++q;
        }
        multiply(n, 2, 0);
    }
    int half = compare(n, &d);
    if (half > 0 || (half == 0 && (sticky || (q & 1))))
        ++q;
    /* Include the leading 1 in q so carry into the next exponent, even
     * from subnormal to normal or from max finite to infinity, is exact. */
    return power < -1022 ? q : ((uint64_t)(power + 1022) << 52) + q;
}

static bool starts(const char *s, const char *word)
{
    while (*word)
        if ((*s++ | 32) != *word++)
            return false;
    return true;
}

double s3_strtod(const char *text, char **end)
{
    const char *p = spaces(text);
    bool negative = *p == '-';
    if (negative || *p == '+')
        ++p;
    uint64_t value = 0;
    if (starts(p, "inf")) {
        value = INF_BITS;
        p += starts(p + 3, "inity") ? 8 : 3;
    } else if (starts(p, "nan")) {
        value = INF_BITS | (HIDDEN >> 1);
        p += 3;
    } else {
        big_t n = {0};
        int64_t scale = 0;
        int taken = 0;
        bool any = false, point = false, sticky = false;
        while ((*p >= '0' && *p <= '9') || (*p == '.' && !point)) {
            if (*p == '.') {
                point = true;
                ++p;
                continue;
            }
            unsigned v = *p++ - '0';
            any = true;
            scale -= point;
            if (!taken && !v)
                continue;
            if (taken < KEEP) {
                multiply(&n, 10, v);
                ++taken;
            } else {
                ++scale;
                sticky |= v != 0;
            }
        }
        if (!any) {
            if (end)
                *end = (char *)text;
            return 0;
        }
        if ((*p | 32) == 'e') {
            const char *e = p + 1;
            bool minus = *e == '-';
            if (minus || *e == '+')
                ++e;
            if (digit(*e) < 10) {
                int64_t exponent = 0;
                while (digit(*e) < 10) {
                    if (exponent <= UINT32_MAX)
                        exponent = 10 * exponent + (*e - '0');
                    ++e;
                }
                scale += minus ? -exponent : exponent;
                p = e;
            }
        }
        int64_t order = scale + taken - 1;
        if (taken && order >= -324)
            value = order > 308 ? INF_BITS : binary(&n, (int)scale, sticky);
    }
    if (end)
        *end = (char *)p;
    value |= (uint64_t)negative << 63;
    double result;
    memcpy(&result, &value, sizeof result);
    return result;
}

static int significant(uint64_t magnitude, char *digits, int count)
{
    if (!magnitude) {
        memset(digits, '0', count);
        return 0;
    }
    int exponent = (int)(magnitude >> 52);
    uint64_t m = (magnitude & (HIDDEN - 1)) | (exponent ? HIDDEN : 0);
    big_t n = {{(uint32_t)m, (uint32_t)(m >> 32)}, m >> 32 ? 2 : 1};
    big_t d = {{1}, 1};
    int shift = (exponent ? exponent : 1) - 1075;
    int order = (bits(&n) - 1 + shift) * 30103 / 100000;
    if (shift > 0)
        scale2(&n, shift);
    else
        scale2(&d, -shift);
    if (order > 0)
        scale10(&d, order);
    else
        scale10(&n, -order);
    /* Correct the log10 estimate with exact comparisons. */
    while (compare(&n, &d) < 0) {
        multiply(&n, 10, 0);
        --order;
    }
    big_t ten = d;
    multiply(&ten, 10, 0);
    while (compare(&n, &ten) >= 0) {
        d = ten;
        multiply(&ten, 10, 0);
        ++order;
    }
    for (int i = 0; i < count; ++i) {
        if (i)
            multiply(&n, 10, 0);
        digits[i] = '0';
        while (compare(&n, &d) >= 0) {
            subtract(&n, &d);
            ++digits[i];
        }
    }
    multiply(&n, 2, 0);
    int half = compare(&n, &d);
    if (half > 0 || (half == 0 && (digits[count - 1] & 1))) {
        int i = count - 1;
        while (i >= 0 && digits[i] == '9')
            digits[i--] = '0';
        if (i >= 0)
            ++digits[i];
        else {
            digits[0] = '1';
            ++order;
        }
    }
    return order;
}

int s3_decimal(char out[32], double value, char style, int precision)
{
    if (precision < 0 || precision > (style == 'e' ? 16 : 17))
        return -1;
    uint64_t raw;
    memcpy(&raw, &value, sizeof raw);
    char *p = out;
    if (raw >> 63)
        *p++ = '-';
    raw &= UINT64_MAX >> 1;
    if (raw >= INF_BITS) {
        memcpy(p, raw == INF_BITS ? "inf" : "nan", 4);
        return (int)(p - out) + 3;
    }
    int n = style == 'e' ? precision + 1 : precision ? precision : 1;
    char digits[17];
    int order = significant(raw, digits, n);
    if (style == 'g')
        while (n > 1 && digits[n - 1] == '0')
            --n;
    if (style == 'e' || order < -4 || order >= (precision ? precision : 1)) {
        *p++ = digits[0];
        if (n > 1)
            *p++ = '.';
        for (int i = 1; i < n; ++i)
            *p++ = digits[i];
        *p++ = 'e';
        *p++ = order < 0 ? '-' : '+';
        int power = order < 0 ? -order : order;
        if (power >= 100)
            *p++ = '0' + power / 100;
        *p++ = '0' + power / 10 % 10;
        *p++ = '0' + power % 10;
    } else {
        for (int i = order < 0 ? order : 0; i < n || i <= order; ++i) {
            if (i == order + 1)
                *p++ = '.';
            *p++ = i < 0 || i >= n ? '0' : digits[i];
        }
    }
    *p = 0;
    return (int)(p - out);
}
