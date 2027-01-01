/* hostile SECONDS SEED FILE...: runs the files and single lines of them with random changes, in
 * machines of random sizes, and looks at the whole block after each. A file whose name ends in html
 * is a page: it is read in pieces, its scripts run, and it gets clicks and is written at any
 * moment. Build it with the sanitizers and with apps/browser/js*.c, see js_engine.md. What a script
 * does wrong is no failure here. A read or write outside, a broken block or a js_run that takes
 * more than a second is one. A call that never ends gets an alarm. */
#define _GNU_SOURCE
#include "js_vm.h"
#include "stress.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { MOST_LINES = 20000, MOST_SIZE = 20000 };
/* Seconds of one js_run. The stress build collects at every step. */
#ifdef JS_STRESS
enum { LONGEST = 10 };
#else
enum { LONGEST = 1 };
#endif
static char *line[MOST_LINES], *file[MOST_LINES], *page[MOST_LINES];
static uint32_t lines, files, pages, state;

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
    "function*g(){yield a;yield*g()}", "async()=>{await a;", "yield*", ".next(a)", ".return(a)",
    ".throw(a)", "for(;;)await 0;", "g.next.call(f(),a)", "await f();", "async function f(){",
    "'%E2%82%'", "class M extends Map{}", "new ", ".size", "document", "document.body",
    "document.documentElement", ".innerHTML", ".innerHTML=s;", ".innerHTML+='<b><p>'+s;",
    ".outerHTML='<i>';", ".textContent", ".textContent=s;", ".remove();", ".append(a,a);",
    ".prepend(s,a);", ".before(a);", ".replaceWith(a,s);", ".replaceChildren(a);", ".firstChild",
    ".lastChild", ".nextSibling", ".parentNode", ".parentNode.removeChild(a);", ".childNodes",
    "document.querySelectorAll('*').forEach(e=>e.remove());", ".insertBefore(a,b);",
    "document.querySelectorAll('*')", ".querySelectorAll('a b>c~d+*:not(.x)')", ".closest(s)",
    ".matches(s)", ".cloneNode(true)", ".setAttribute(s,s);", ".setAttribute('id',s);",
    ".style.color=s;", ".style", ".classList.toggle(s);", ".classList.add(...a);", ".dataset.a=s;",
    ".attributes", ".value=s;", "document.write(s);", "document.write('<b>',s,'<p');",
    "document.write('<script>document.write(1)<\\/script>');", "document.createElement('script')",
    "document.createElement('template')", "document.createElement(s)", ".src=s;", ".content",
    "setTimeout(f);", "setInterval(f,1);", "clearTimeout(1);", "addEventListener('load',f);",
    ".addEventListener('x',f,{once:true});", ".dispatchEvent(new Event('x',{bubbles:true}));",
    ".onclick=f;", ".click();", "new URL(s,a)", "location=s;", "location.hash=s;",
    "history.pushState(0,0,s);", "new URLSearchParams(s)", ".searchParams.set(s,s);", ".hash=s;",
    ".compareDocumentPosition(a)", "new DOMParser().parseFromString(s)", "localStorage.a=s;",
    "Function(s)()", "btoa(s)", "atob(s)", "document.title=s;", "instanceof HTMLInputElement",
    "new IntersectionObserver(f).observe(a);", "document.currentScript", "window[s]",
    "fetch(s).then(r=>r.json()).then(print);", "fetch(s)", "fetch(a,{signal:a.signal});",
    "a=await fetch(s);", ".clone()", ".then(r=>r.text()).then(t=>{a=t;print(t.length,t)});",
    ".headers.get(a)", "a=new XMLHttpRequest;", ".open('GET',s);", ".send();", ".abort();",
    ".responseType='json';", ".responseText", ".response", ".getAllResponseHeaders()",
    ".onreadystatechange=f;", ".addEventListener('load',function(){s+=this.response});",
    "new AbortController", ".signal"};

/* The same for HTML. */
static const char *const tag[] = {
    "<", ">", "</", "/>", "<!--", "-->", "--", "<!", "<?", "=", "=\"", "='", "\"", "'", "&", "&#",
    "&#x10ffff;", "&#0;", "&amp", "&copy;", "&thisisaverylongnameofnothing;", "\xff", "\xc5",
    "\x01", "\n", " ", "<p>", "</p>", "<b>", "</b>", "<div>", "</div>", "<table><tr><td>",
    "</table>", "<li>", "<ul>", "</ul>", "<option>", "<select>", "<svg>", "</svg>", "<svg/>",
    "<template>", "</template>", "<textarea>", "</textarea>", "<title>", "</title>", "<style>",
    "</style>", "<noscript>", "</noscript>", "<html a=1>", "<head>", "</head>", "<body b>",
    "</body>", "</html>", "<br>", "<img src=x onclick='event.preventDefault()' onload=f()>",
    "<script>", "</script>", "<script src=a>", "<script src=a async>", "<script src=a defer>",
    "<script type=module>", "<script nomodule>", "<script>document.write('<script src=a>')</script>",
    "<script>document.body.remove()</script>", "<script>document.documentElement.remove()</script>",
    "<script>document.currentScript.parentNode.innerHTML=''</script>",
    "<script>addEventListener('click',e=>{e.target.remove();e.preventDefault()})</script>",
    "<a href='../../?#'>", "<pre>", "<h1>", "</h2>", " id=a", " class='a b'", " style='a:b;c:url(",
    " onclick=", " a a=1 a=2 A=3", "<div><div><div><div><div><div><div><div><div><div><div><div>"};
/* clang-format on */

static char *mutant(size_t *size, bool html)
{
    static char text[MOST_SIZE + 64];
    const char *from = html ? page[rnd(pages)] : rnd(2) ? line[rnd(lines)] : file[rnd(files)];
    size_t n = strlen(from);
    n = n < MOST_SIZE ? n : MOST_SIZE;
    if (html) { /* a part of it, as the whole would take most of the time */
        const size_t begin = rnd(3) ? rnd((uint32_t)n) : 0;
        from += begin;
        n -= begin;
        n = rnd(3) ? rnd((uint32_t)n) : n;
    }
    memcpy(text, from, n);
    for (uint32_t turns = rnd(html ? 20 : 6); turns--;) {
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
            what = html && rnd(3) ? tag[rnd(sizeof tag / sizeof *tag)]
                                  : piece[rnd(sizeof piece / sizeof *piece)];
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

/* --- Pages --- */

static struct {
    const char *html;
    size_t size;
    char *source[200]; /* They stay as long as the machine. */
    uint32_t sources;
} open_page;

static const char *give(char *source)
{
    open_page.source[open_page.sources++] = source;
    return source;
}

static const char *script(void *of, const char *address, size_t n, size_t *size)
{
    print(of, address, n);
    return rnd(4) && open_page.sources < 200 ? give(mutant(size, false)) : NULL;
}

static const char *put_aside(void *of, const char *text, size_t size)
{
    (void)of;
    if (rnd(2) || open_page.sources == 200)
        return NULL;
    const size_t whole = (size + 32 + 15) & ~(size_t)15;
    char *copy = aligned_alloc(16, whole);
    memcpy(copy, text, size);
    memset(copy + size, 0, whole - size);
    return give(copy);
}

/* What a request gets: an answer with a few other bytes, and sometimes only its beginning. */
static js_gets_t get(void *of, const char *address, size_t n, js_got_t *got)
{
    static const struct {
        const char *text;
        size_t size;
    } whole[] = {
#define TEXT(text) {text, sizeof text - 1}
        TEXT(""),
        TEXT("1"),
        TEXT("\xc5"),
        TEXT("\xef\xbb\xbf"),
        TEXT("\xef\xbb\xbf{\"a\": [1, 2.5e3, -0, true, null]}"),
        TEXT("{\"a\": {\"b\": {\"c\": [[[[{}, {\"d\": \"\\ud83d\\ude00 \\n\"}]]]]}}, \"length\": "
             "9}"),
        TEXT("[\"za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87\", \"\xf0\x9f\x98\x80\", "
             "\"\xed\xa0\x80\xed\xb0\x80\", \"\xff\0\xf0\"]"),
        TEXT("<p>za\xc5\xbc\0\xe2\x80\xa8 <b>x</b></p>\r\n\xf0\x9f"),
        TEXT("[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[["),
#undef TEXT
    };
    static const char *const types[] = {
        "", "application/json", "text/html; charset=\xff", "x",
        "a type that is longer than what the machine keeps of it, as "
        "nobody needs to know more than that about what comes"};
    const uint32_t which = rnd(sizeof whole / sizeof *whole), some = rnd(5);
    print(of, address, n);
    if (n < 9 || memcmp(address, "http", 4) || memchr(address, '#', n))
        abort();
    if (!rnd(4) || open_page.sources == 200)
        return rnd(2) ? JS_BROKEN : JS_LATER;
    got->size = whole[which].size;
    if (!rnd(3))
        got->size = rnd((uint32_t)got->size + 1);
    char *text = calloc(1, got->size + JS_PAD);
    memcpy(text, whole[which].text, got->size);
    for (uint32_t i = 0; i < some && got->size; i++)
        text[rnd((uint32_t)got->size)] = (char)rnd(256);
    got->text = give(text);
    got->type = types[rnd(sizeof types / sizeof *types)];
    got->status = rnd(3) ? 200 : (int)rnd(0);
    return JS_GIVEN;
}

static bool put(void *of, const char *text, size_t size)
{
    print(of, text, size);
    return rnd(999);
}

static bool copy(void *of, uint32_t at, uint32_t size)
{
    if (at > open_page.size || size > open_page.size - at)
        abort();
    return put(of, open_page.html + at, size);
}

static uint32_t entity(void *of, const char *name)
{
    print(of, name, strlen(name));
    return rnd(2) ? 0 : rnd(0x10ffff);
}

static void go(void *of, const char *address, size_t n, uint32_t form)
{
    print(of, address ? address : "", address ? n : form & 0);
}

static double slowest;

static bool well(js_vm_t *vm, double from)
{
    const double took = now() - from;
    slowest = took > slowest ? took : slowest;
    alarm(10 * LONGEST);
    if (js_check(vm) && took < LONGEST)
        return true;
    printf(took < LONGEST ? "a broken block\n" : "%.2f s in one call\n", took);
    return false;
}

/* Reads one page, runs it and plays with it. */
static bool run_page(js_vm_t *vm)
{
    static const char *const types[] = {"click", "x", "load", "input", "submit", ""};
    char why[100];
    const char *at = open_page.html, *const end = at + open_page.size;
    bool read = false;
    if (!js_page(vm, rnd(9) ? "https://example.org/a/page.html?q=1#top" : ""))
        return true;
    for (int turn = 0; turn < 60; turn++) {
        double from = now();
        if (!read) {
            const uint32_t n = rnd(3) ? 4096 : 1 + rnd(50);
            const js_state_t went = js_read(vm, &at, (size_t)(end - at) < n ? end : at + n);
            if (!well(vm, from))
                return false;
            if (went == JS_DEAD)
                break;
            if (at == end && went == JS_RAN)
                read = js_read_end(vm);
            turn -= went == JS_RAN;
            if (went == JS_RAN)
                continue;
        }
        const js_state_t went = js_run(vm, 1000);
        if (!well(vm, from))
            return false;
        if (!rnd(6))
            js_write(vm, rnd(2));
        if (went == JS_DEAD)
            break;
        if (went == JS_FAILED)
            js_why(vm, why, sizeof why);
        if (went == JS_RAN) {
            js_prevented(vm);
            js_forward(vm, rnd(2) ? js_wait(vm) : (int32_t)rnd(100));
            if (rnd(2))
                js_event(vm, rnd(30), types[rnd(6)]);
        }
        if (!well(vm, now()))
            return false;
    }
    js_write(vm, rnd(2));
    return well(vm, now());
}

int main(int argc, char **argv)
{
    static const js_host_t host = {
        .print = print, .random = begin_random, .now = date, .zone = zone};
    static const js_host_t both[] = {{.print = print,
                                      .now = date,
                                      .script = script,
                                      .keep = put_aside,
                                      .write = put,
                                      .entity = entity,
                                      .go = go,
                                      .get = get},
                                     {.print = print,
                                      .now = date,
                                      .script = script,
                                      .write = put,
                                      .copy = copy,
                                      .entity = entity,
                                      .go = go,
                                      .get = get}};
    if (argc < 4)
        return 2;
    const double end = now() + atof(argv[1]);
    state = (uint32_t)atol(argv[2]);
    state += !state;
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
        if (strstr(argv[i], ".html"))
            page[pages++] = text;
        else
            file[files++] = text;
        fclose(f);
    }
    uint32_t ran = 0, failed = 0, paused = 0, dead = 0, sum = 0;
    uint32_t runs = 0;
    while (now() < end) {
        const uint32_t seed = state; /* With it the same comes first. */
        size_t block = rnd(3) ? 8192 + rnd(40000) : 160 * 1024, size;
        block &= ~(size_t)7;
        void *mem = aligned_alloc(16, (block + 15) & ~(size_t)15);
        memset(mem, 0xaa, block);
        if (pages && (!files || rnd(2))) {
            js_vm_t *vm = js_start(mem, block, &both[rnd(2)], &sum);
            char *html = mutant(&open_page.size, true);
            open_page.html = html;
            FILE *last = fopen("build/hostile.last", "wb"); /* for when the sanitizer stops this */
            if (last) {
                fprintf(last, "seed %u\n", seed);
                fwrite(html, 1, open_page.size, last);
                fclose(last);
            }
            if (vm && !run_page(vm)) {
                printf("with the seed %u\n", seed);
                keep(html, open_page.size, block);
                return 1;
            }
            runs++;
            while (open_page.sources)
                free(open_page.source[--open_page.sources]);
            free(html);
            free(mem);
            continue;
        }
        js_vm_t *vm = js_start(mem, block, &host, &sum);
        for (uint32_t i = 0, n = 1 + rnd(3); i < n && vm; i++) {
            char *src = mutant(&size, false), why[100];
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
    printf("%u ran, %u failed (%u out of memory), %u endless, %u pages, slowest js_run %.0f ms\n",
           ran, failed, dead, paused, runs, slowest * 1000);
    return 0;
}
