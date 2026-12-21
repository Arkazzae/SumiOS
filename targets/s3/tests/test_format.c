#include <stdarg.h>
#include "test.h"
#include "../format.h"
#include "../decimal.h"
#include <stdlib.h>
#include <float.h>
#include <stdint.h>
#include <math.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

static uint64_t raw(double value)
{
    uint64_t u;
    memcpy(&u, &value, 8);
    return u;
}

static void parse(const char *s)
{
    char *a, *b;
    double system = strtod(s, &a);
    double native = s3_strtod(s, &b);
    CHECK_EQ(a - s, b - s);
    CHECK(isnan(system) ? isnan(native) : raw(system) == raw(native));
}

static void decimal(double v, int precision)
{
    char expected[64], actual[64];
    int length = snprintf(expected, sizeof expected, "%.*g", precision, v);
    CHECK_EQ(s3_snprintf(actual, sizeof actual, "%.*g", precision, v), length);
    CHECK(!strcmp(actual, expected));
    parse(expected);
    if (precision == 17 && !isnan(v))
        CHECK_EQ(raw(s3_strtod(actual, NULL)), raw(v));
    length = snprintf(expected, sizeof expected, "%.11e", v);
    CHECK_EQ(s3_snprintf(actual, sizeof actual, "%.11e", v), length);
    CHECK(!strcmp(actual, expected));
    parse(expected);
}

static void numbers(void)
{
    const char *tests[] = {"", "-.", "  +7.125e-", ".3E+7 m", "  -123.456e00123!", "1.e-9999",
        "9e999999999999999", "+nan", "INFINITY", "-inf", "1.7976931348623157e308",
        "1.7976931348623159e308", "2.2250738585072014e-308", "4.9406564584124654e-324",
        "2.4703282292062327e-324", "2.4703282292062328e-324", "9007199254740993",
        "1.00000000000000011102230246251565404236316680908203125"};
    for (unsigned i = 0; i < sizeof tests / sizeof *tests; ++i)
        parse(tests[i]);
    char long_text[1200];
    const char *half = tests[sizeof tests / sizeof *tests - 1];
    size_t n = strlen(half);
    memcpy(long_text, half, n);
    memset(long_text + n, '0', 1100 - n);
    long_text[1100] = 0;
    parse(long_text);
    long_text[1099] = '1';
    parse(long_text);
    memset(long_text, '9', 1100);
    strcpy(long_text + 1100, "e-1423");
    parse(long_text);
    const double edges[] = {0, -0.0, 0.1, 0.3, 0.000099999, 0.00001, 99999.5, 1.25, 1.75,
        9.5, 2.5, 3.5, DBL_MAX, -DBL_MIN, 0x1p-1074, INFINITY, -INFINITY, NAN};
    for (unsigned i = 0; i < sizeof edges / sizeof *edges; ++i)
        for (int p = 0; p <= 17; ++p)
            decimal(edges[i], p);

    uint64_t u = 42;
    for (int i = 0; i < 8192; ++i) {
        u = u * UINT64_C(6364136223846793005) + 1;
        double v;
        memcpy(&v, &u, 8);
        if (isfinite(v)) {
            decimal(v, i % 17);
            decimal(v, 17);
        }
    }
}

static int through(char *out, size_t capacity, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int n = s3_vsnprintf(out, capacity, format, args);
    va_end(args);
    return n;
}

int main(void)
{
    char expected[64], actual[64];
    for (size_t n = 0; n <= sizeof actual; ++n) {
        memset(expected, 0x55, sizeof expected);
        memset(actual, 0x55, sizeof actual);
        int length = snprintf(expected, n, "%s %d° %02d %03i %u %%", "Tilt", INT_MIN, 4, -1, UINT_MAX);
        CHECK_EQ(s3_snprintf(actual, n, "%s %d° %02d %03i %u %%", "Tilt", INT_MIN, 4, -1, UINT_MAX),
                 length);
        CHECK(!memcmp(expected, actual, sizeof actual));
    }
    CHECK_EQ(s3_snprintf(NULL, 0, "%d", 0), 1);
    CHECK_EQ(s3_snprintf(actual, 8, "%0256d", 1), -1);
    CHECK_EQ(s3_snprintf(actual, 8, "bad%"), -1);
    CHECK(!strcmp(actual, "bad"));
    CHECK_EQ(s3_snprintf(actual, 32, "%08lx %2d %.*s %c", 123456ul, 5, 2, "Sumi", '!'), 16);
    CHECK(!strcmp(actual, "0001e240  5 Su !"));
    /* Percent-encoding as the Subsonic client writes it. */
    CHECK_EQ(s3_snprintf(actual, 8, "%%%02X%x", 0xe9, 0xab), 5);
    CHECK(!strcmp(actual, "%E9ab"));
    CHECK_EQ(through(actual, 6, "%s=%d", "level", 42), 8);
    CHECK(!strcmp(actual, "level"));
    CHECK_EQ(s3_snprintf(actual, 4, "%.*g", 12, 0.3), 3);
    CHECK(!strcmp(actual, "0.3"));
    CHECK_EQ(s3_snprintf(actual, 4, "%.11e", -0.3), 18);
    CHECK(!strcmp(actual, "-3."));
    CHECK_EQ(s3_snprintf(NULL, 0, "%.*g", 18, 0.1), -1);
    char *end;
    CHECK_EQ(s3_strtol(" -2147483648", &end, 10), INT32_MIN);
    CHECK_EQ(*end, 0);
    CHECK_EQ(s3_strtol("2147483648!", &end, 10), INT32_MAX);
    CHECK_EQ(*end, '!');
    CHECK_EQ(s3_strtoul("0xffffffff", NULL, 0), UINT32_MAX);
    CHECK_EQ(s3_strtoul("-1", NULL, 10), UINT32_MAX);
    CHECK_EQ(s3_strtoul("070", NULL, 0), 56);
    CHECK_EQ(s3_strtoul("0x", &end, 16), 0);
    CHECK_EQ(*end, 'x');
    numbers();
    TEST_END();
}
