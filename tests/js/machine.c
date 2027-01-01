/* machine [options] FILE...: runs scripts one after the other in one machine, as a page would, and
 * writes what they print. compare.js, programs.js and reduce.js run this, see js_engine.md.
 *
 *   -n        a machine of its own for each, after a line with its name
 *   -m        the scripts are modules
 *   -u        how much memory each took
 *   -b BYTES  the size of the block
 *   -s STEPS  for one js_run
 *   -t TURNS  so many js_run, and then the script is endless
 *   -e, -r, -o N   with JS_STRESS: collects at every Nth step, seed, no room once in N times */
#include "js_run.h"
#include "stress.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print(void *of, const char *text, size_t size)
{
    (void)of;
    for (size_t i = 0; i < size; i++)
        if ((uint8_t)text[i] == 0xed && i + 2 < size && (uint8_t)text[i + 1] >= 0xa0) {
            fputs("\xef\xbf\xbd", stdout); /* Node writes half a pair like this. */
            i += 2;
        } else
            putchar(text[i]);
}

static uint32_t begin_random(void *of)
{
    (void)of;
    return 12345;
}

/* A time that stays, in a zone without summer time, so that Node can say the same. */
static double now(void *of)
{
    (void)of;
    return 1798797600123;
}

static int zone(void *of, int64_t utc)
{
    (void)of;
    (void)utc;
    return -180;
}

static char *source(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    *size = (size_t)ftell(f);
    rewind(f);
    size_t whole = (*size + 16 + 15) & ~(size_t)15;
    char *src = aligned_alloc(16, whole);
    memset(src, 0, whole);
    if (fread(src, 1, *size, f) != *size)
        exit(2);
    fclose(f);
    return src;
}

int main(int argc, char **argv)
{
    static const js_host_t host = {
        .print = print, .random = begin_random, .now = now, .zone = zone};
    bool module = false, usage = false, fresh = false;
    uint32_t block = 160 * 1024, steps = 1000, turns = 100000;
    js_vm_t *vm = NULL;
    void *mem = NULL;
    int bad = 0;
    for (int i = 1; i < argc; i++) {
        uint32_t *number = NULL;
        if (argv[i][0] == '-')
            switch (argv[i][1]) {
            case 'm':
                module = true;
                continue;
            case 'n':
                fresh = true;
                continue;
            case 'u':
                usage = true;
                continue;
            case 'b':
                number = &block;
                break;
            case 's':
                number = &steps;
                break;
            case 't':
                number = &turns;
                break;
#ifdef JS_STRESS
            case 'e':
                number = &stress_every;
                break;
            case 'r':
                number = &stress_seed;
                break;
            case 'o':
                number = &stress_odds;
                break;
#endif
            }
        if (number && i + 1 < argc) {
            *number = (uint32_t)strtoul(argv[++i], NULL, 10);
            continue;
        }
        if (fresh)
            printf("== %s\n", argv[i]);
        if (!vm || fresh) {
            if (!mem)
                mem = aligned_alloc(16, (block + 15) & ~(size_t)15);
            memset(mem, 0xaa, block);
            vm = js_start(mem, block, &host, NULL);
        }
        size_t size;
        char *src = source(argv[i], &size);
        if (!vm || !js_load(vm, src, size, module)) {
            puts("! not loaded");
            return 2;
        }
        js_state_t went = JS_PAUSED;
        uint32_t turn = 0;
        while (turn++ < turns && went == JS_PAUSED)
            went = js_run(vm, steps);
        if (went != JS_RAN) {
            char why[200] = "endless";
            if (went == JS_FAILED)
                js_why(vm, why, sizeof why);
            printf("! %s\n", why);
            bad = 1;
        }
        fflush(stdout);
        if (usage) {
            js_usage_t u = js_usage(vm);
            fprintf(stderr,
                    "%s: %u turns, %u bytes used, at most %u, %u collections, %u functions "
                    "compiled, %u names\n",
                    argv[i], turn, u.used, u.most, u.collections, u.compiled, u.names);
        }
    }
    return bad;
}
