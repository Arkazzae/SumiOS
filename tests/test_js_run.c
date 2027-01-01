/* The browser's JavaScript engine: that the cases in tests/js/run print what Node printed for them
 * (the .txt beside each, see js_engine.md), also in small blocks, that hostile scripts end as they
 * should, and that the tables it looks through by halves are in order. */
#include "js_vm.h"
#include "test.h"
#include <string.h>

enum { BLOCK = 160 * 1024 };
static _Alignas(16) char block[BLOCK];

static char *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("%s is missing\n", path);
        exit(EXIT_FAILURE);
    }
    fseek(f, 0, SEEK_END);
    *size = (size_t)ftell(f);
    rewind(f);
    size_t whole = (*size + 16 + 15) & ~(size_t)15;
    char *text = aligned_alloc(16, whole);
    memset(text, 0, whole);
    if (fread(text, 1, *size, f) != *size)
        exit(EXIT_FAILURE);
    fclose(f);
    return text;
}

static void print(void *out, const char *text, size_t size)
{
    for (size_t i = 0; i < size; i++)
        if ((uint8_t)text[i] == 0xed && i + 2 < size && (uint8_t)text[i + 1] >= 0xa0) {
            fputs("\xef\xbf\xbd", out); /* Node writes half a pair like this. */
            i += 2;
        } else
            putc(text[i], out);
}

static uint32_t begin_random(void *out)
{
    (void)out;
    return 1;
}

/* As in tests/js/machine.c, where Node says the same. */
static double now(void *out)
{
    (void)out;
    return 1798797600123;
}

static int zone(void *out, int64_t utc)
{
    (void)out;
    (void)utc;
    return -180;
}

static const js_host_t host = {.print = print, .random = begin_random, .now = now, .zone = zone};

/* What a script prints, and then with ! how it failed. For the caller. */
static char *ran(const char *src, size_t size, uint32_t bytes, uint32_t turns)
{
    char *made, why[200] = "endless";
    size_t length;
    FILE *out = open_memstream(&made, &length);
    memset(block, 0xaa, sizeof block);
    js_vm_t *vm = js_start(block, bytes, &host, out);
    js_state_t went = JS_PAUSED;
    CHECK(vm);
    if (vm && js_load(vm, src, size, false)) {
        while (turns-- && went == JS_PAUSED)
            went = js_run(vm, 1000);
        CHECK(js_check(vm));
        if (went == JS_FAILED)
            js_why(vm, why, sizeof why);
    }
    if (went != JS_RAN)
        fprintf(out, "! %s\n", why);
    fclose(out);
    return made;
}

static void test_cases(const char *name)
{
    char path[64];
    size_t size, want_size;
    snprintf(path, sizeof path, "tests/js/run/%s.js", name);
    char *src = read_file(path, &size);
    snprintf(path, sizeof path, "tests/js/run/%s.txt", name);
    char *want = read_file(path, &want_size), *got = ran(src, size, BLOCK, 1000);
    /* An error instead of an answer would fit an engine that fails as well. */
    CHECK(*want && *want != '!' && !strstr(want, "\n! "));
    size_t at = 0;
    while (want[at] && want[at] == got[at])
        at++;
    CHECK(want[at] == got[at]);
    if (want[at] != got[at])
        printf("%s: want %.60s\n  got %.60s\n", path, want + at, got + at);
    free(got);

    /* With less memory it ends sooner or comes to the same. */
    for (uint32_t bytes = 8192; bytes < BLOCK; bytes += 6000) {
        got = ran(src, size, bytes, 1000);
        char *end = strstr(got, "! out of memory\n");
        CHECK(end ? !strncmp(got, want, (size_t)(end - got)) : !strcmp(got, want));
        free(got);
    }
    free(src);
    free(want);
}

static void test_hostile(void)
{
#define DEEP "RangeError: Maximum call stack size exceeded"
    static const char *const pairs[][2] = {
        /* time */
        {"for (;;);", "! endless\n"},
        {"while (1) {}", "! endless\n"},
        {"do continue; while (1)", "! endless\n"},
        {"const f = () => { try { f() } finally { f() } }; f()", "! endless\n"},
        {"for (;;) try { null.x } catch (e) {}", "! endless\n"},
        {"for (const x of {[Symbol.iterator]() { return this }, next() { return {} }});",
         "! endless\n"},
        {"const a = []; a.length = 1e9; print(a.indexOf(1), a.includes(1), a.includes(undefined), "
         "a.join(''), Object.keys(a).length, a.length = 0)",
         "-1 false true  0 0\n"},
        {"let s = 'a'; while (s.length < 30000) s += s; print((s + 'b').indexOf(s.slice(1) + 'c'), "
         "(s + 'b').indexOf(s.slice(9) + 'b'))",
         "-1 9\n"},
        {"let s = 'a'; while (s.length < 20000) s += s; const a = [], t = s + 1; "
         "for (let i = 0; i < 9000; i++) a[i] = t; print(a.indexOf(t), a.indexOf(s + 2))",
         "! RangeError: This takes too long\n"},
        {"let o = {}; for (let i = 0; i < 2000; i++) { o = Object.create(o); o['k' + i % 50] = i } "
         "let n = 0; for (const k in o) n++; print(n, o.missing)",
         "50 undefined\n"},
        {"let o = {}; for (let i = 0; i < 2200; i++) { o = Object.create(o); o['k' + i] = i } "
         "for (const k in o);",
         "! RangeError: This takes too long\n"},
        /* depth */
        {"function f() { return f() } f()", "! " DEEP "\n"},
        {"const f = () => [1].map(f); f()", "! " DEEP "\n"},
        {"const o = {toString() { return `${this}` }}; try { o + 1 } catch (e) { print(e.message) "
         "}",
         "Maximum call stack size exceeded\n"},
        {"class A { constructor() { new A() } } new A()", "! " DEEP "\n"},
        {"const o = {get a() { return this.a }}; o.a", "! " DEEP "\n"},
        {"let a = []; for (let i = 0; i < 3000; i++) a = [a]; String(a)", "! " DEEP "\n"},
        /* memory */
        {"let s = 'x'; for (;;) s += s", "! out of memory\n"},
        {"let s = ''; for (;;) s += 'some text'", "! out of memory\n"},
        {"let a; for (;;) a = [a]", "! out of memory\n"},
        {"const a = []; for (;;) a.push(a)", "! out of memory\n"},
        {"const o = {}; for (let i = 0;; i++) o['k' + i] = i", "! out of memory\n"},
        {"const o = {}; for (let i = 0;; i++) o[i] = i", "! out of memory\n"},
        {"let f; for (;;) { const g = f; f = () => g }", "! out of memory\n"},
        {"const a = []; a.length = 1e9; a.reverse()", "! out of memory\n"},
        {"const a = []; a[1e7] = 1", "! out of memory\n"},
        {"try { for (let a = [];;) a = [a] } catch (e) { print(1) } finally { print(2) }",
         "! out of memory\n"},
        {"for (;;) { let a = [1, 2, 3], s = `${a}`; if (s.length != 5) print(s) }", "! endless\n"},
        {"const a = []; for (let i = 0; i < 8000; i++) a[i] = i; for (;;) a.slice(1)",
         "! endless\n"},
        {"const a = []; for (let i = 0; i < 8000; i++) a[i] = i; for (;;) a.join()", "! endless\n"},
        /* values that are not what they seem */
        {"throw null", "! null\n"},
        {"throw {}", "! object\n"},
        {"throw Object.defineProperty({}, 'name', {get() { throw 1 }})", "! object: object\n"},
        {"const e = new Error('a'); e.name = e; throw e", "! object: a\n"},
        {"[].length = -1", "! RangeError: Invalid array length\n"},
        {"Array(1.5)", "! RangeError: Invalid array length\n"},
        {"Object.setPrototypeOf(Object.prototype, {})", "! TypeError: Cyclic object value\n"},
        {"'x'.repeat(1e9)", "! RangeError: Number out of range\n"},
    /* A call that needs much of the stack only when the one inside of it has filled the rest. */
#define TEN "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
        {"const kept = [], h = (...a) => a.length; function big(i) { kept.push([i, i]); return "
         "h(" TEN TEN TEN TEN TEN TEN TEN TEN TEN TEN TEN TEN
         "1) } for (let i = 0;; i++) if (big(i) != 121) print('wrong')",
         "! out of memory\n"},
        {"const kept = [], s = 'some text'; for (let i = 0;; i++) kept.push(s.replace(/t/g, '<$&>' "
         "+ i))",
         "! out of memory\n"},
        /* patterns, and what promises and the library do for ever */
        {"/(x+x+)+y/.test('x'.repeat(32))", "! RangeError: This takes too long\n"},
        {"/(?:a|b)*c/.test('ab'.repeat(20000))", "! out of memory\n"},
        {"for (;;) /a*b/.test('aaaaaaaaaaaaaaaaaaaa')", "! endless\n"},
        {"const f = () => { Promise.resolve().then(f) }; f(); print(1)", "1\n! endless\n"},
        {"const p = Promise.resolve(); for (;;) p.then(() => 1)", "! out of memory\n"},
        /* functions that stand still */
        {"async function* f() {} print(typeof f); f()",
         "function\n! SyntaxError: for await and async generators are not supported\n"},
        {"const all = [], f = async () => { await new Promise(() => 1) }; for (;;) all.push(f())",
         "! out of memory\n"},
        {"const all = []; function* g() { yield 1 } for (;;) { const i = g(); i.next(); "
         "all.push(i) }",
         "! out of memory\n"},
        {"(async () => { for (;;) await 0 })()", "! endless\n"},
        {"(async function f() { await 0; f() })()", "! endless\n"},
        {"(async function f() { await f() })()", "! out of memory\n"},
        {"(async function f(n) { if (n) await f(n - 1); return n })(99).then(print)", "99\n"},
        {"function* g() { yield* g() } for (const v of g());", "! " DEEP "\n"},
        {"let i = (function* () { yield 1; print(i.next().done); yield 2 })(); for (const v of i) "
         "print(v)",
         "1\ntrue\n2\n"},
        {"function* g() { yield 1 } const f = g().next; try { f() } catch (e) { print(e.name) } "
         "try { f.call((async () => { await 1 })()) } catch (e) { print(e.name) }",
         "TypeError\n"},
        {"queueMicrotask(() => null.x); print(1)",
         "1\n! TypeError: Cannot read properties of null (reading 'x')\n"},
        {"const m = new Map; for (let i = 0;; i++) m.set(i, 'x'.repeat(999) + i)",
         "! out of memory\n"},
        {"const s = new Set([1]); for (const x of s) { s.delete(x); s.add(x) }", "! endless\n"},
        {"let d = '['; while (d.length < 2000) d += d; JSON.parse(d)",
         "! SyntaxError: This is not valid JSON\n"},
        {"let d = '1'; for (let i = 0; i < 200; i++) d = '[' + d + ']'; "
         "print(JSON.stringify(JSON.parse(d)) == d)",
         "true\n"},
        {"let d = []; for (let i = 0; i < 3000; i++) d = [d]; JSON.stringify(d)", "! " DEEP "\n"},
        {"const o = {toJSON() { return o }}; JSON.stringify({o}); const a = []; a[0] = a; "
         "JSON.stringify(a)",
         "! TypeError: Cyclic object value\n"},
        {"label: let n = 0", "! SyntaxError: no { here\n"},
    };
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++) {
        size_t size = strlen(pairs[i][0]), whole = (size + 16 + 15) & ~(size_t)15;
        char *src = aligned_alloc(16, whole);
        memset(src, 0, whole);
        memcpy(src, pairs[i][0], size);
        char *got = ran(src, size, BLOCK, 500);
        CHECK(!strcmp(got, pairs[i][1]));
        if (strcmp(got, pairs[i][1]))
            printf("%s\n  gives %.200s  want  %s", pairs[i][0], got, pairs[i][1]);
        free(got);
        free(src);
    }
}

/* A source that is nothing but one thing inside the other. */
static void test_nested(void)
{
    static const char *const open[] = {"[", "(", "{", "a(", "x=>", "if(1)", "-", "!", "{a:", "`${"};
    enum { SIZE = 60000 };
    char *src = aligned_alloc(16, SIZE + 16);
    for (size_t i = 0; i < sizeof open / sizeof *open; i++) {
        memset(src, 0, SIZE + 16);
        for (size_t at = 0, n = strlen(open[i]); at + n <= SIZE; at += n)
            memcpy(src + at, open[i], n);
        char *got = ran(src, SIZE, BLOCK, 100);
        CHECK(*got == '!');
        free(got);
    }
    free(src);
}

static void test_tables(void)
{
    js_vm_t *vm = js_start(block, sizeof block, &host, NULL);
    /* The names of one letter and the empty one come first, and the words by their bytes. */
    for (uint32_t i = NAME_EMPTY + 2; i < NAMES_WORDS; i++) {
        js_text_t a = js_name_text(vm, i - 1), b = js_name_text(vm, i);
        CHECK(js_compare(&a, &b) < 0);
        CHECK(js_intern(vm, b.p, b.n, ~0u, 0) == NAME(i));
    }
    for (unsigned id = 0; id < JS_BUILTINS; id++) {
        if (id == B_INTERNAL) /* in the order of js_library.h */
            continue;
        uint32_t n;
        const js_fixed_t *f = js_fixed(id, &n);
        for (uint32_t i = 0; i < n; i++) {
            CHECK(!i || f[i - 1].name < f[i].name);
            CHECK(js_find_fixed(id, NAME(f[i].name)) == &f[i]);
        }
    }
}

int main(void)
{
    test_tables();
    test_cases("values");
    test_cases("functions");
    test_cases("classes");
    test_cases("objects");
    test_cases("errors");
    test_cases("library");
    test_cases("regex");
    test_cases("json");
    test_cases("collections");
    test_cases("promise");
    test_cases("generators");
    test_cases("async");
    test_cases("date");
    test_cases("uri");
    test_hostile();
    test_nested();
    TEST_END();
}
