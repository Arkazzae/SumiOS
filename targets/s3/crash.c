#include "crash.h"
#include "store.h"
#include <string.h>

#ifndef __XTENSA__
s3_kept_t s3_kept;
#endif
#define CRASH_KEY "crash"

static uint32_t s3_fault_check(const s3_crash_t *c)
{
    const uint8_t *p = (const uint8_t *)c;
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < offsetof(s3_crash_t, check); ++i) {
        crc ^= p[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
    }
    return ~crc;
}

void s3_fault_record(unsigned kind, uint32_t pc, uint32_t caller, uint32_t cause, uint32_t address)
{
    s3_crash_t *c = &S3_KEPT->crash;
    const s3_run_t *run = &S3_KEPT->run;
    c->magic = 0;
    c->kind = (uint8_t)kind;
    c->cause = (uint8_t)cause;
    c->task = (uint8_t)run->task;
    c->zero = 0;
    c->pc = pc;
    c->caller = caller;
    c->address = address;
    c->seconds = run->ms / 1000;
    c->build = run->build;
    memcpy(c->app, run->app, sizeof c->app);
    memcpy(c->app_version, run->app_version, sizeof c->app_version);
    memcpy(c->version, run->version, sizeof c->version);
    c->magic = S3_CRASH_MAGIC;
    c->check = s3_fault_check(c);
}

/* Printable and ended, so a damaged string is never shown. */
static bool s3_crash_string(const char *s, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        if (!s[i])
            return true;
        if (s[i] < ' ' || s[i] > '~')
            return false;
    }
    return false;
}

static bool s3_crash_sound(const s3_crash_t *c)
{
    return c->magic == S3_CRASH_MAGIC && c->check == s3_fault_check(c) &&
           c->kind > S3_CRASH_NONE && c->kind < S3_CRASH_KINDS && s3_crash_string(c->app, sizeof c->app) &&
           s3_crash_string(c->app_version, sizeof c->app_version) &&
           s3_crash_string(c->version, sizeof c->version);
}

/* A smashed stack puts data where an address belongs. Outside the parts
 * of the map that this system uses a value says nothing of the place and
 * may be a piece of somebody's text. */
static uint32_t s3_crash_place(uint32_t at, bool code)
{
    static const struct { uint32_t from, size; } map[] = {
        {0x40000000, 0x60000}, {0x40370000, 0x70000},  /* ROM, internal RAM as code */
        {0x42100000, 0x260000}, {0x43000000, 0x40000}, /* the system, the app's window */
        {0x3c100000, 0x5d0000}, {0x3d000000, 0x40000}, /* the same as data */
        {0x3fc88000, 0x78000}, {0x3ff00000, 0x20000},  /* internal RAM, ROM */
        {0x50000000, 0x2000}, {0x60000000, 0xd1000},   /* RTC memory, peripherals */
        {0, 0x1000},                                   /* through a null pointer */
    };
    for (unsigned i = 0; i < (code ? 4 : sizeof map / sizeof *map); ++i)
        if (at - map[i].from < map[i].size)
            return at;
    return 0;
}

void s3_crash_boot(uint32_t reset, uint32_t build, const char version[32])
{
    s3_crash_t *c = &S3_KEPT->crash;
    s3_run_t *run = &S3_KEPT->run;
    bool watchdog = false, kept = false;
    switch (reset) {
    case 7: case 8: case 9: case 11: case 13: case 17:
        watchdog = true;
        /* fall through */
    case 3: case 12: /* Software. */
        kept = true;
    }
    if (watchdog && !s3_crash_sound(c) && run->magic == S3_RUN_MAGIC)
        s3_fault_record(S3_CRASH_HANG, 0, 0, 0, 0);
    /* The addresses of another build point at other code. */
    if (!kept || !s3_crash_sound(c) || c->build != build ||
        strncmp(c->version, version, sizeof c->version - 1))
        memset(c, 0, sizeof *c);
    memset(run, 0, sizeof *run);
    run->build = build;
    memcpy(run->version, version, sizeof run->version - 1);
    run->magic = S3_RUN_MAGIC;
}

bool s3_crash_take(s3_crash_t *out)
{
    s3_crash_t *c = &S3_KEPT->crash;
    bool ok = s3_crash_sound(c);
    if (ok) {
        *out = *c;
        out->pc = s3_crash_place(out->pc, true);
        /* A return address holds the window increment in its top two bits. */
        out->caller = s3_crash_place((out->caller & 0x3fffffff) | 0x40000000, true);
        out->address = s3_crash_place(out->address, false);
        out->check = s3_fault_check(out);
    }
    memset(c, 0, sizeof *c);
    return ok;
}

void s3_crash_app(const char *id, const char *version)
{
    s3_run_t *run = &S3_KEPT->run;
    memset(run->app, 0, sizeof run->app);
    memset(run->app_version, 0, sizeof run->app_version);
    if (!id)
        return;
    memcpy(run->app_version, version, strnlen(version, sizeof run->app_version - 1));
    memcpy(run->app, id, strnlen(id, sizeof run->app - 1));
}

void s3_crash_keep(const s3_crash_t *crash)
{
    s3_app_save(S3_SYSTEM_ID, CRASH_KEY, crash, sizeof *crash);
}

bool s3_crash_last(s3_crash_t *out)
{
    return s3_app_load(S3_SYSTEM_ID, CRASH_KEY, out, sizeof *out) == sizeof *out && s3_crash_sound(out);
}

static char *s3_crash_put(char *to, const char *s)
{
    while (*s)
        *to++ = *s++;
    return to;
}

static char *s3_crash_hex(char *to, const char *name, uint32_t value)
{
    to = s3_crash_put(to, name);
    for (int shift = 28; shift >= 0; shift -= 4)
        *to++ = "0123456789abcdef"[value >> shift & 15];
    return to;
}

static char *s3_crash_number(char *to, const char *name, uint32_t value)
{
    char digits[11] = "";
    char *p = digits + 10;
    do {
        *--p = '0' + value % 10;
        value /= 10;
    } while (value);
    return s3_crash_put(s3_crash_put(to, name), p);
}

void s3_crash_text(const s3_crash_t *c, char out[S3_CRASH_TEXT])
{
    static const char *const kinds[] = {"none", "hang", "fault", "double", "break", "stop",
                                        "stack"};
    _Static_assert(sizeof kinds / sizeof *kinds == S3_CRASH_KINDS, "a kind without its word");
    char *p = s3_crash_put(out, c->app[0] ? c->app : "system");
    if (c->app[0]) {
        p = s3_crash_put(p, " ");
        p = s3_crash_put(p, c->app_version);
    }
    p = s3_crash_put(p, "\n");
    p = s3_crash_put(p, kinds[c->kind < S3_CRASH_KINDS ? c->kind : 0]);
    p = s3_crash_number(p, " ", c->cause);
    p = s3_crash_number(p, "  task ", c->task);
    p = s3_crash_number(p, "  ", c->seconds);
    p = s3_crash_put(p, " s\n");
    p = s3_crash_hex(p, "pc ", c->pc);
    p = s3_crash_hex(p, " from ", c->caller);
    p = s3_crash_hex(p, "\nat ", c->address);
    p = s3_crash_hex(p, " build ", c->build);
    p = s3_crash_put(p, "\n");
    p = s3_crash_put(p, c->version);
    p = s3_crash_put(p, "\n");
    *p = 0;
}
