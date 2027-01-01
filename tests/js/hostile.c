/* hostile SECONDS SEED FILE...: runs the files and single lines of them with random changes, in
 * machines of random sizes, and looks at the whole block after each. Build it with the sanitizers
 * and with apps/browser/js*.c, see js_engine.md. What a script does wrong is no failure here. A
 * read or write outside, a broken block or a js_run that takes more than a second is one. */
#define _GNU_SOURCE
#include "js_vm.h"
#include "stress.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { MOST_LINES = 20000, MOST_SIZE = 20000 };
/* Seconds of one js_run. The stress build collects at every step. */
#ifdef JS_STRESS
enum { LONGEST = 10 };
#else
enum { LONGEST = 1 };
#endif
static char *line[MOST_LINES], *file[MOST_LINES];
static uint32_t lines, files, state;

static uint32_t rnd(uint32_t n)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return n ? state % n : 0;
}

/* clang-format off */
static const char *const piece[] = {
    "0", "-1", "1e9", "1073741823", "4294967295", "1e300", "NaN", "undefined", "null", "''", "[]",
    "{}", "({})", "a", "this", "arguments", "function(){}", "x=>x", "class{}", "...", "?.", "??",
    "**", "`${", "}`", "new ", "super", "yield ", "await ", "async ", "#p", "=>", "\\u{1f600}",
    "\xf0\x9f\x98\x80", "\xc5\xbc", "\xed\xa0\x80", "\xff", "\xf0", "\xe2\x80\xa8", ".length=1e9",
    ".length=0", ".push(1)", ".sort()", ".join('')", ".concat(a)", ".reverse()", ".splice(1,1e9)",
    ".slice(-1)", ".split('')", ".split('a')", ".indexOf('a')", ".includes()", ".shift()",
    ".unshift(1,2)", ".map(x=>x)", ".toString(2)", ".constructor", ".__proto__", ".prototype",
    ".call(1)", ".apply(1,a)", ".bind(1)", "for(;;);", "while(1);", "for(const x of a)",
    "for(var k in a)", "try{", "}catch(e){", "}finally{", "throw 1;", "return;", "break;",
    "continue;", "switch(a){case 1:", "label:", "delete a[0]", "Object.freeze(a)",
    "Object.defineProperty(a,1,{get(){return a}})", "Object.setPrototypeOf(a,b)",
    "{get a(){return this.a}}", "{toString(){return this}}", "{valueOf(){return{}}}",
    "{[Symbol.iterator](){return this},next(){return{value:1}}}", "a+=a;", "s+=s;", "f();",
    "function f(){return f()}", "a=[a,a];", "String(a)", "Symbol()", "Math.max(...a)", "print(a);",
    ".replace(/(a|b)*/g,x=>a)", ".match(/./gu)", ".split(/(?=.)/)", "/(?:a*)*b/", "/(.)\\1+?$/im",
    "/[^]/y", "(?:", "{2,}", "*?", "|", "\\b", "[^", "new RegExp(a,'g')", ".exec(a)", ".test(s)",
    ".lastIndex=1e9", ".flat(1/0)", ".sort(()=>a.length=0)", ".fill(a)", ".repeat(99)",
    ".padEnd(1e4,a)", "JSON.parse(a)", "JSON.stringify(a)", "JSON.stringify(a,a,a)", "'[[1,{\"a\":'",
    "{toJSON(){return a}}", "new Map([[a,a]])", "new Set(a)", "new WeakMap", ".add(a)", ".set(a,a)",
    ".delete(a)", ".clear()", ".entries()", ".next()", "for(const x of a){a.delete(x);a.add(x)}",
    "new Promise((a,b)=>{a(a);b(b)})", "Promise.resolve(a).then(f,f)", "Promise.all(a)",
    ".then(x=>f())", "{then(a){a(this)}}", "queueMicrotask(f);", "new Date(a)", "Date.parse(a)",
    ".setMonth(a)", ".toISOString()", "encodeURIComponent(a)", "decodeURI(a)", "unescape('%u'+a)",
    "'%E2%82%'", "class M extends Map{}", "new ", ".size"};
/* clang-format on */

static char *mutant(size_t *size)
{
    static char text[MOST_SIZE + 64];
    const char *from = rnd(2) ? line[rnd(lines)] : file[rnd(files)];
    size_t n = strlen(from);
    n = n < MOST_SIZE ? n : MOST_SIZE;
    memcpy(text, from, n);
    for (uint32_t turns = rnd(6); turns--;) {
        size_t at = rnd((uint32_t)n + 1), gone = 0, more = 0;
        const char *what = "";
        switch (rnd(6)) {
        case 0:
            gone = rnd(4) + 1;
            break;
        case 1:
            gone = rnd(60);
            break;
        case 2:
            what = piece[rnd(sizeof piece / sizeof *piece)];
            more = strlen(what);
            gone = rnd(3);
            break;
        case 3: /* a piece of another line */
            what = line[rnd(lines)];
            more = strlen(what);
            what += rnd((uint32_t)more + 1);
            more = strlen(what);
            more = more < 400 ? rnd((uint32_t)more + 1) : rnd(400);
            break;
        case 4: { /* the same again */
            static char again[200];
            more = rnd(sizeof again);
            more = more < n - at ? more : n - at;
            memcpy(again, text + at, more);
            what = again;
            break;
        }
        default:
            if (n)
                text[at < n ? at : n - 1] = (char)rnd(256);
        }
        gone = gone < n - at ? gone : n - at;
        if (n - gone + more > MOST_SIZE)
            continue;
        memmove(text + at + more, text + at + gone, n - at - gone);
        memcpy(text + at, what, more);
        n += more - gone;
    }
    size_t whole = (n + 16 + 15) & ~(size_t)15;
    char *src = aligned_alloc(16, whole);
    memcpy(src, text, n);
    memset(src + n, 0, whole - n);
    *size = n;
    return src;
}

static void print(void *of, const char *text, size_t size)
{
    uint32_t *sum = of;
    for (size_t i = 0; i < size; i++)
        *sum = *sum * 31 + (uint8_t)text[i];
}

static uint32_t begin_random(void *of)
{
    (void)of;
    return state;
}

/* Dates, from NaN to what is too large for one. */
static double date(void *of)
{
    (void)of;
    return rnd(9) ? rnd(0) * 1e3 : rnd(2) ? 1e300 : -1e17 / rnd(3);
}

static int zone(void *of, int64_t utc)
{
    (void)of;
    return utc & 1 ? -720 : (int)rnd(900);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void keep(const char *src, size_t size, size_t block)
{
    FILE *f = fopen("build/hostile.js", "wb");
    if (f) {
        fwrite(src, 1, size, f);
        fclose(f);
    }
    printf("kept in build/hostile.js, for a block of %zu bytes\n", block);
}

int main(int argc, char **argv)
{
    static const js_host_t host = {
        .print = print, .random = begin_random, .now = date, .zone = zone};
    if (argc < 4)
        return 2;
    const double end = now() + atof(argv[1]);
    state = (uint32_t)atol(argv[2]) | 1;
#ifdef JS_STRESS
    stress_every = 7;
    stress_seed = state;
#endif
    for (int i = 3; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        char *text = NULL;
        size_t room = 0;
        ssize_t n;
        if (!f)
            continue;
        while (lines < MOST_LINES && (n = getline(&text, &room, f)) > 0)
            line[lines++] = strdup(text);
        rewind(f);
        text = realloc(text, MOST_SIZE + 1);
        text[fread(text, 1, MOST_SIZE, f)] = 0;
        file[files++] = text;
        fclose(f);
    }
    uint32_t ran = 0, failed = 0, paused = 0, dead = 0, sum = 0;
    double slowest = 0;
    while (now() < end) {
        size_t block = rnd(3) ? 8192 + rnd(40000) : 160 * 1024, size;
        block &= ~(size_t)7;
        void *mem = aligned_alloc(16, (block + 15) & ~(size_t)15);
        memset(mem, 0xaa, block);
        js_vm_t *vm = js_start(mem, block, &host, &sum);
        for (uint32_t i = 0, n = 1 + rnd(3); i < n && vm; i++) {
            char *src = mutant(&size), why[100];
            js_state_t went = JS_FAILED;
            FILE *last = fopen("build/hostile.last", "wb"); /* for when the sanitizer stops this */
            if (last) {
                fwrite(src, 1, size, last);
                fclose(last);
            }
            bool loaded = js_load(vm, src, size, !rnd(8));
            for (int turn = 0; loaded && turn < 20; turn++) {
                double from = now();
                went = js_run(vm, 1000);
                double took = now() - from;
                slowest = took > slowest ? took : slowest;
                if (!js_check(vm) || took > LONGEST) {
                    printf(took > LONGEST ? "%.2f s in one js_run\n" : "a broken block\n", took);
                    keep(src, size, block);
                    return 1;
                }
                if (went == JS_RAN || (went == JS_FAILED && rnd(2)))
                    break; /* or else what promises left to do comes */
            }
            if (went == JS_FAILED) {
                js_why(vm, why, sizeof why);
                dead += !strcmp(why, "out of memory");
            }
            ran += went == JS_RAN;
            paused += went == JS_PAUSED;
            failed += went == JS_FAILED;
            js_usage(vm);
            if (rnd(2)) { /* The sources have to stay, so the machine ends with them. */
                free(src);
                break;
            }
            /* This one is left to the machine, which still points there. */
            static char *left[4];
            static uint32_t next;
            free(left[next]);
            left[next] = src;
            next = (next + 1) % 4;
        }
        free(mem);
    }
    printf("%u ran, %u failed (%u out of memory), %u endless, slowest js_run %.0f ms\n", ran,
           failed, dead, paused, slowest * 1000);
    return 0;
}
