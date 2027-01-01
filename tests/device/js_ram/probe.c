/* The loops of apps/browser/js_scan.c in assembly against their twins in C. First both have to give
 * the same, for the samples in tests/data/js and for random bytes at every place in a block. Then
 * it counts what each takes for a byte of the samples, and what the parser takes.
 *
 * On the chip the counts are cycles. The emulator has none: there they are instructions. */
#include "js_scan.h"
#include <string.h>

static inline uint32_t cycles(void)
{
    uint32_t v;
    __asm__ volatile("rsr.ccount %0" : "=a"(v)::"memory");
    return v;
}

#ifdef EMULATED
int host_call(int number, int a, int b, int c); /* emulator.S */

static void send(const char *s)
{
    host_call(4, 1, (int)s, (int)strlen(s));
}

/* A nanosecond clock of 32 ns for an instruction and 40 MHz for the counter: 1.28 each. */
static uint32_t since(uint32_t from)
{
    return (uint32_t)((uint64_t)(cycles() - from) * 25 / 32);
}

static void progress(void)
{
}
#else
#include "usb.h"
#define send     usb_send
#define progress s3_ram_progress /* The ROM can leave its watchdogs on. */

static uint32_t since(uint32_t from)
{
    return cycles() - from;
}
#endif

/* The samples, each from a multiple of 16 and with JS_PAD zeros behind it. */
#define SAMPLE(name)                                                                               \
    __asm__(".section .rodata\n.align 16\nsample_" #name ": .incbin \"" SAMPLES "/" #name          \
            ".js\"\n"                                                                              \
            "sample_" #name "_end: .fill 48, 1, 0\n.previous\n");                                  \
    extern const char sample_##name[], sample_##name##_end[]
SAMPLE(page);
SAMPLE(modern);
SAMPLE(slashes);

enum { TEXT = 4096, ROOM = 6000, BLOCKS = TEXT / 16 };
static _Alignas(16) char text[TEXT + JS_PAD];
static uint16_t masks[2][BLOCKS + 2];
static js_node_t nodes[ROOM], open[2][JS_WINDOW * 16];
static uint32_t random_state = 2463534242u, wrong;

static uint32_t next_random(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    return random_state ^= random_state << 5;
}

static void line(const char *name, const uint32_t *values, int n)
{
    char out[100], *p = out;
    while (*name)
        *p++ = *name++;
    for (; n--; values++) {
        char digits[10];
        int count = 0;
        uint32_t v = *values;
        do
            digits[count++] = (char)('0' + v % 10);
        while (v /= 10);
        *p++ = ' ';
        while (count)
            *p++ = digits[--count];
    }
    *p++ = '\n';
    *p = 0;
    send(out);
}

static void check(bool same, const char *what, uint32_t at)
{
    if (!same && wrong++ < 8)
        line(what, &at, 1);
}

/* --- Whether both give the same --- */

static const js_set_t sets[] = {JS_SET('"', '\\', '\n'), JS_SET('*', '\n', '\xe2'),
                                JS_SET('\0', '\x80', '\xff'), JS_SET('`', '$', '\\')};

static void same_index(uint32_t blocks)
{
    memset(masks, 0xa5, sizeof masks);
    js_index(text, masks[0], blocks);
    js_index_plain(text, masks[1], blocks);
    check(!memcmp(masks[0], masks[1], sizeof masks[0]), "!index", blocks);
}

static void same_find(uint32_t from, uint32_t end)
{
    for (size_t i = 0; i < sizeof sets / sizeof *sets; i++)
        check(js_find(text + from, text + end, &sets[i]) ==
                  js_find_plain(text + from, text + end, &sets[i]),
              "!find", from);
}

static void same_name(uint32_t from)
{
    check(js_name(text + from) == js_name_plain(text + from), "!name", from);
}

/* Both walk over one window from every mark that stops them, in `room` nodes. */
static void same_brackets(uint32_t from, uint32_t blocks, uint32_t room)
{
    js_walk_t w[2];
    js_index_plain(text + from, masks[0], blocks);
    memset(open, 0, sizeof open);
    for (int i = 0; i < 2; i++) {
        js_node_t *base = open[i] + room;
        w[i] = (js_walk_t){.left = masks[0][0],
                           .at = text + from + 31,
                           .mask = masks[0],
                           .last = masks[0] + blocks - 1,
                           .open = base - 1,
                           .limit = open[i],
                           .base = base,
                           .src = text};
        base[-1] = (js_node_t){.kind = '}'};
    }
    for (const char *p = text; p;) {
        p = js_brackets(&w[0]);
        const char *q = js_brackets_plain(&w[1]);
        bool same = p == q && w[0].left == w[1].left && w[0].at == w[1].at &&
                    w[0].mask == w[1].mask && w[0].open - open[0] == w[1].open - open[1] &&
                    !memcmp(w[0].open, w[1].open, (size_t)((char *)w[0].base - (char *)w[0].open));
        check(same, "!brackets", from);
        if (!same || w[0].open == w[0].base)
            return;
    }
}

static void same_all(uint32_t size)
{
    for (uint32_t blocks = 0; blocks <= size / 16; blocks += 1 + blocks / 2)
        same_index(blocks);
    for (uint32_t from = 0; from < size; from++) {
        if (from % 64 == 0)
            progress();
        same_name(from);
        same_find(from, size);
        same_find(from, from + next_random() % 40);
        same_find(from + next_random() % 20, from);
        if (from % 16 == 0 && size - from >= 16) {
            uint32_t left = (size - from) / 16, most = left < JS_WINDOW ? left : JS_WINDOW;
            same_brackets(from, most, JS_WINDOW * 16);
            same_brackets(from, 1 + next_random() % most, 1 + next_random() % 6);
        }
    }
}

static void fill(const char *signs, uint32_t count, uint32_t often, uint32_t size)
{
    for (uint32_t i = 0; i < size; i++) {
        uint32_t r = next_random();
        text[i] = signs && r % 100 >= often ? 'a'
                  : signs                   ? signs[(r >> 8) % count]
                                            : (char)(r >> 8);
    }
    memset(text + size, 0, JS_PAD);
}

static void compare(void)
{
    static const char signs[] = "\"'`/\\(){}()|~\x7f \n.$*\x01\x1f\x20\x80\xe2\xff\0&*+,z{";
    /* Each value of a byte at each place of a block, among letters and among zeros. */
    for (uint32_t byte = 0; byte < 256; byte++) {
        progress();
        for (uint32_t at = 0; at < 16; at++) {
            memset(text, byte & 1 ? 'a' : 0, 64);
            text[16 + at] = (char)byte;
            same_index(4);
            same_name(16 + at);
            same_find(at, 48);
            same_find(16 + at, 17 + at);
        }
    }
    for (uint32_t turn = 0; turn < 60; turn++) {
        uint32_t size = 1 + next_random() % 500;
        fill(NULL, 0, 0, size);
        same_all(size);
        fill(signs, sizeof signs - 1, 3 + turn, size);
        same_all(size);
    }
}

/* --- What they take --- */

enum { RUNS = 5 };

/* The least of a few runs: the first one also loads code and data into the caches. */
#define LEAST(result, work)                                                                        \
    do {                                                                                           \
        uint32_t least_ = ~0u;                                                                     \
        for (int run_ = 0; run_ < RUNS; run_++) {                                                  \
            uint32_t from_ = cycles();                                                             \
            work;                                                                                  \
            uint32_t took_ = since(from_);                                                         \
            least_ = took_ < least_ ? took_ : least_;                                              \
        }                                                                                          \
        (result) = least_;                                                                         \
    } while (0)

static void brackets(const char *(*walk)(js_walk_t *), uint32_t size)
{
    for (uint32_t from = 0, n; from < size; from += 16 * n) {
        n = (size - from) / 16 < JS_WINDOW ? (size - from) / 16 : JS_WINDOW;
        js_node_t *base = open[0] + JS_WINDOW * 16;
        js_walk_t w = {.left = masks[0][from / 16],
                       .at = text + from + 31,
                       .mask = masks[0] + from / 16,
                       .last = masks[0] + from / 16 + n - 1,
                       .open = base - 1,
                       .limit = open[0],
                       .base = base,
                       .src = text};
        base[-1] = (js_node_t){.kind = 0}; /* so that nothing closes it */
        while (walk(&w))
            continue;
    }
}

static uint32_t names(const char *(*name)(const char *), uint32_t size)
{
    uint32_t n = 0;
    for (const char *p = text; p < text + size; p++)
        if (js_kinds[(uint8_t)*p] == KIND_NAME) {
            p = name(p);
            n++;
        }
    return n;
}

static __attribute__((noinline)) const char *name_asm(const char *p)
{
    return js_name(p);
}

static __attribute__((noinline)) const char *name_plain(const char *p)
{
    return js_name_plain(p);
}

static bool functions(js_t *j, const char *src, uint32_t size, uint32_t from, uint32_t *count)
{
    uint32_t end = from + j->count;
    for (uint32_t i = from; i < end; i++) {
        if (nodes[i].kind != N_BODY)
            continue;
        (*count)++;
        if (!js_body(j, src, size, &nodes[i], nodes[i + 1].kind == N_FUNC ? nodes[i + 1].op : 0,
                     nodes + end, ROOM - end, false) ||
            !functions(j, src, size, end, count))
            return false;
    }
    return true;
}

static void sample(const char *name, const char *src, const char *end)
{
    uint32_t size = (uint32_t)(end - src), whole = size & ~15u, v[5] = {whole};
    bool ok = true;
    js_t j;
    memcpy(text, src, size);
    memset(text + size, 0, JS_PAD);
    same_all(size);
    send(name);

    LEAST(v[1], js_index(text, masks[0], whole / 16));
    LEAST(v[2], js_index_plain(text, masks[0], whole / 16));
    line("index", v, 3);
    LEAST(v[1], js_find(text, text + whole, &sets[2]));
    LEAST(v[2], js_find_plain(text, text + whole, &sets[2]));
    line("find", v, 3);
    LEAST(v[1], brackets(js_brackets, whole));
    LEAST(v[2], brackets(js_brackets_plain, whole));
    line("brackets", v, 3);
    LEAST(v[1], v[3] = names(name_asm, size));
    LEAST(v[2], v[3] = names(name_plain, size));
    line("name", v, 4);

    v[0] = size;
    LEAST(v[1], ok = js_parse(&j, text, size, nodes, ROOM, false) && ok);
    v[2] = j.count;
    line("script", v, 3);
    LEAST(v[1], {
        v[2] = 0;
        ok = js_parse(&j, text, size, nodes, ROOM, false) && functions(&j, text, size, 0, &v[2]) &&
             ok;
    });
    line("functions", v, 3);
    check(ok, "!parse", j.error_at);
}

void measure_parser(void)
{
#ifndef EMULATED
    if (*(volatile unsigned *)0x600c0060 & 0xfff) { /* not the 40 MHz crystal of the ROM */
        send("!clock\n");
        return;
    }
#endif
    send("@ready\n");
    uint32_t start = cycles(), took;
    compare();
    took = since(start);
    line("compared", &took, 1);
    sample("page\n", sample_page, sample_page_end);
    sample("modern\n", sample_modern, sample_modern_end);
    sample("slashes\n", sample_slashes, sample_slashes_end);
    line("wrong", &wrong, 1);
    send("@done\n");
}
