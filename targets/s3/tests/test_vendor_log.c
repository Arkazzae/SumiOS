/* The log of the closed driver: every line fits one packet of the USB port,
 * holds words of its own and numbers and nothing else, and what nobody read in
 * time is counted. */
#include "../vendor/log.h"
#include "test.h"
#include <limits.h>
#include <string.h>

static char line[VL_LINE];

static size_t word(const char *p) { return strspn(p, "abcdefghijklmnopqrstuvwxyz"); }

/* "@wifi 12 word( word -3)*" and the end of the line. */
static bool plain(const char *p, unsigned *numbers)
{
    if (strncmp(p, "@wifi ", 6))
        return false;
    p += 6;
    size_t n = strspn(p, "0123456789");
    if (!n || p[n] != ' ' || !word(p + n + 1))
        return false;
    p += n + 1;
    p += word(p);
    for (*numbers = 0; *p == ' '; ++*numbers) {
        n = word(++p);
        if (!n || p[n] != ' ')
            return false;
        p += n + 1;
        p += *p == '-';
        n = strspn(p, "0123456789abcdef");
        if (!n || n > 8)
            return false;
        p += n;
    }
    return !strcmp(p, "\n");
}

static bool says(const char *want) { return vl_next(line) && !strcmp(line, want); }

int main(void)
{
    static const int32_t ENDS[] = {INT32_MIN, -9999, -1, 0, 999999, 1000000, INT32_MAX};
    CHECK(!vl_next(line) && !vl_waits());
    for (unsigned step = 0; step < VL_STEPS; ++step)
        for (unsigned i = 0; i < sizeof ENDS / sizeof *ENDS; ++i) {
            unsigned numbers;
            memset(line, 'x', sizeof line);
            vl_add(UINT32_MAX, step, ENDS[i], ENDS[i], ENDS[i]);
            CHECK(vl_waits());
            CHECK(vl_next(line));
            CHECK(memchr(line, 0, sizeof line) != NULL);
            CHECK(plain(line, &numbers) && numbers >= 1 && numbers <= 3);
            CHECK(!vl_next(line) && !vl_waits());
        }
    vl_add(1234, VL_LINK, 2, 204, 7);
    vl_add(1240, VL_ANSWER, 0x1110, 77, 9);
    vl_add(1250, VL_HEAP, -50000, 78123, 5000000);
    vl_add(1251, VL_FAULT, 1, 28, (int32_t)0x4207abcd);
    CHECK(says("@wifi 1234 link why 2 reason 204 reached 7\n"));
    CHECK(says("@wifi 1240 answer code 1110 sae 77\n"));
    CHECK(says("@wifi 1250 heap free -9999 least 78123 refused 999999\n"));
    CHECK(says("@wifi 1251 fault kind 1 cause 28 pc 4207abcd\n"));

    /* The newest are kept, and how many went before them is told once. */
    for (unsigned i = 0; i < 100; ++i)
        vl_add(i, VL_CLOCK, (int32_t)i, 0, 0);
    CHECK(says("@wifi 60 missed lines 60\n"));
    for (unsigned i = 60; i < 100; ++i) {
        char want[VL_LINE];
        snprintf(want, sizeof want, "@wifi %u clock set %u\n", i, i);
        CHECK(says(want));
    }
    CHECK(!vl_next(line));
    TEST_END();
}
