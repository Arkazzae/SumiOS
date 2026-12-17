/* The system's table of functions for apps, and the word at OS_TABLE_AT that points to it. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "sumios.h"
#include "heap_memory_layout.h"
#include "package.h"
#include "system/run.h"
#include "system/services.h"

/* The heap never hands out the word, so it holds the address from start to restart. */
SOC_RESERVE_MEMORY_REGION(OS_TABLE_AT, OS_TABLE_AT + 16, os_table);

/* These may lock or allocate. The table holds versions that say so, so that a stuck app is not
 * stopped in the middle of them. */
static int held_vsnprintf(char *out, size_t size, const char *format, va_list args)
{
    app_hold();
    int n = vsnprintf(out, size, format, args);
    app_release();
    return n;
}

static int held_snprintf(char *out, size_t size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int n = held_vsnprintf(out, size, format, args);
    va_end(args);
    return n;
}

static double held_strtod(const char *s, char **end)
{
    app_hold();
    double v = strtod(s, end);
    app_release();
    return v;
}

#define snprintf  held_snprintf
#define vsnprintf held_vsnprintf
#define strtod    held_strtod

#define EXPORT(name) +1
enum {
    COUNT = 0
#include "exports.h"
};
#undef EXPORT

#define EXPORT(name) (void (*)(void))(name),
static const os_table_t table = {
    .count = COUNT,
    .functions =
        {
#include "exports.h"
        },
};
#undef EXPORT

void table_start(void)
{
    *(const void *volatile *)OS_TABLE_AT = &table;
}

uint32_t table_count(void)
{
    return table.count;
}
