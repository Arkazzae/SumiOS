/* The document of the browser's engine: what HTML becomes when it was read and written again, in
 * pieces of any size, what the scripts of a page do to it, and that hostile pages end as they
 * should. The answers are written by hand, as Node has no document. */
#include "js_vm.h"
#include "test.h"
#include <stdlib.h>
#include <string.h>

enum { BLOCK = 200 * 1024 };
static _Alignas(16) char block[BLOCK];

/* The page that is open, and where everything goes that it prints and writes. */
typedef struct {
    const char *html;
    size_t size;
    FILE *out;
    char *source[100]; /* of its scripts that come from files, and what its requests get */
    int sources;
    int32_t clock;          /* what it waited for its timers */
    const js_got_t *answer; /* to every request, or NULL */
    js_gets_t went;         /* with that */
    int asked;
} page_t;

static void print(void *of, const char *text, size_t size)
{
    const page_t *page = of;
    fwrite(text, 1, size, page->out);
}

static bool put(void *of, const char *text, size_t size)
{
    print(of, text, size);
    return true;
}

static bool copy(void *of, uint32_t at, uint32_t size)
{
    const page_t *page = of;
    CHECK(at <= page->size && size <= page->size - at);
    fwrite(page->html + at, 1, size, page->out);
    return true;
}

static uint32_t entity(void *of, const char *name)
{
    (void)of;
    return !strcmp(name, "ndash") ? 0x2013 : 0;
}

static double now(void *of)
{
    const page_t *page = of;
    return 1798797600123 + page->clock;
}

/* The file with that name among those of the tests. */
static const char *script(void *of, const char *address, size_t n, size_t *size)
{
    page_t *page = of;
    char path[1000];
    snprintf(path, sizeof path, "tests/js/page/%.*s", (int)n, address);
    FILE *f = memchr(address, '/', n) ? NULL : fopen(path, "rb");
    if (!f)
        return NULL;
    CHECK(page->sources < 100);
    char *text = aligned_alloc(16, 4096);
    memset(text, 0, 4096);
    *size = fread(text, 1, 4000, f);
    fclose(f);
    return page->source[page->sources++] = text;
}

/* As in page.c: a file for an address in the folder of the page, and 404 when there is none. What
 * has `later` in its address comes the next time, and another computer cannot be reached. */
static js_gets_t get(void *of, const char *address, size_t n, js_got_t *got)
{
    static const char near[] = "https://example.org/a/";
    const size_t skip = sizeof near - 1;
    page_t *page = of;
    page->asked++;
    if (page->answer) {
        *got = *page->answer;
        return page->went;
    }
    fprintf(page->out, "< %.*s\n", (int)n, address);
    for (size_t i = 0; i + 5 <= n; i++)
        if (!memcmp(address + i, "later", 5))
            return JS_LATER;
    if (n <= skip || memcmp(address, near, skip))
        return JS_BROKEN;
    const char *query = memchr(address, '?', n);
    n = query ? (size_t)(query - address) : n;
    got->text = script(of, address + skip, n - skip, &got->size);
    got->status = got->text ? 200 : 404;
    got->type =
        n > 5 && !memcmp(address + n - 5, ".json", 5) ? "application/json; charset=utf-8" : "";
    return JS_GIVEN;
}

static void go(void *of, const char *address, size_t n, uint32_t form)
{
    const page_t *page = of;
    if (address)
        fprintf(page->out, "> %.*s\n", (int)n, address);
    else
        fprintf(page->out, "> form %u\n", form);
}

#define CALLS                                                                                      \
    .print = print, .now = now, .write = put, .entity = entity, .script = script, .go = go,        \
    .get = get
static const js_host_t host = {CALLS}, saving = {CALLS, .copy = copy};

/* Everything that there is to do, with the timers of three seconds when the page is there. False
 * when it cannot go on. */
static bool run(js_vm_t *vm, page_t *page, bool whole)
{
    char why[200];
    for (uint32_t turns = 1000; turns--;) {
        js_state_t went = js_run(vm, 1000);
        CHECK(js_check(vm));
        if (went == JS_RAN) {
            const int32_t wait = whole ? js_wait(vm) : -1;
            if (wait < 0 || page->clock + wait > 3000)
                return true;
            page->clock += wait;
            js_forward(vm, wait);
        } else if (went != JS_PAUSED) {
            js_why(vm, why, sizeof why);
            fprintf(page->out, "! %s\n", why);
            if (went == JS_DEAD)
                return false;
        }
    }
    fprintf(page->out, "! endless\n");
    return true;
}

/* Reads a page and runs its scripts. NULL when it does not fit. */
static js_vm_t *begin(page_t *page, size_t piece, uint32_t bytes, const js_host_t *how)
{
    memset(block, 0xaa, sizeof block);
    js_vm_t *vm = js_start(block, bytes, how, page);
    if (!vm || !js_page(vm, "https://example.org/a/page.html?q=1#top"))
        return NULL;
    const char *at = page->html, *const end = at + page->size;
    while (at < end) {
        js_state_t went = js_read(vm, &at, (size_t)(end - at) < piece ? end : at + piece);
        CHECK(js_check(vm));
        if (went == JS_DEAD || (went == JS_PAUSED && !run(vm, page, false)))
            return NULL;
    }
    return js_read_end(vm) ? vm : NULL;
}

static void end(page_t *page)
{
    fclose(page->out);
    while (page->sources)
        free(page->source[--page->sources]);
}

/* What the page prints, then with ! what failed, and the page itself. For the caller. */
static char *shown(const char *html, size_t size, size_t piece, uint32_t bytes,
                   const js_host_t *how, bool scripts)
{
    char *made;
    size_t length;
    page_t page = {.html = html, .size = size, .out = open_memstream(&made, &length)};
    js_vm_t *vm = begin(&page, piece, bytes, how);
    if (vm) {
        run(vm, &page, true);
        CHECK(js_write(vm, scripts));
    } else
        fputs("! no room\n", page.out);
    end(&page);
    return made;
}

/* Without the three elements that every page has. */
static void test_reading(void)
{
    int told = 0;
#define PAGE(head, body) "<html><head>" head "</head><body>" body "</body></html>"
    static const char *const pairs[][2] = {
        {"", PAGE("", "")},
        {"text", PAGE("", "text")},
        {"<!DOCTYPE html><html lang=pl><p>a", "<!DOCTYPE html><html lang=\"pl\"><head></head><body>"
                                              "<p>a</p></body></html>"},
        {" <title>a</title> <meta charset=utf-8> <p>b",
         PAGE("<title>a</title><meta charset=\"utf-8\">", "<p>b</p>")},
        {"<head></head><script>1</script><body id=x>a<body id=y class=z>b</body>c</html>d",
         "<html><head><script>1</script></head><body id=\"x\" class=\"z\">abcd</body></html>"},
        /* text and entities */
        {"a &amp; b &lt;i&gt; &quot;&apos;&nbsp;&#65;&#x42;&ndash;",
         PAGE("", "a &amp; b &lt;i&gt; \"'&nbsp;AB\xe2\x80\x93")},
        {"&nope; &amp &; &#; &#xzz; &#0; &#55296; a&b AT&T; &amp;amp;",
         PAGE("", "&amp;nope; &amp;amp &amp;; &amp;#; &amp;#xzz; \xef\xbf\xbd \xef\xbf\xbd a&amp;b "
                  "AT&amp;T; &amp;amp;")},
        {"1 < 2 <3 </ x>< p>", PAGE("", "1 &lt; 2 &lt;3 &lt; p&gt;")},
        {"\xc5\xbc\xc3\xb3\xc5\x82w \xf0\x9f\x98\x80 \xff", PAGE("", "\xc5\xbc\xc3\xb3\xc5\x82w "
                                                                     "\xf0\x9f\x98\x80 \xff")},
        {"<p>a\n\n  </p>\n\n   <p> </p>\n<pre> \n\n </pre>",
         PAGE("", "<p>a\n\n  </p>\n<p> </p>\n<pre> \n\n </pre>")},
        /* attributes */
        {"<a  HREF = '?a=1&amp;b=2&c=\"3\"' x y=z/ X=2 =q>b</a>",
         PAGE("", "<a href=\"?a=1&amp;b=2&amp;c=&quot;3&quot;\" x=\"\" y=\"z/\" =q=\"\">b</a>")},
        {"<br/><img src=a.png/><hr / ><input value = \"a>b\">c",
         PAGE("", "<br><img src=\"a.png/\"><hr><input value=\"a>b\">c")},
        /* what ends by itself */
        {"<p>a<p>b<div>c<p>d</div>e</p>f", PAGE("", "<p>a</p><p>b</p><div>c<p>d</p></div>ef")},
        {"<ul><li>a<li>b<ul><li>c</ul><li>d</ul>",
         PAGE("", "<ul><li>a</li><li>b<ul><li>c</li></ul></li><li>d</li></ul>")},
        {"<dl><dt>a<dd>b<dt>c</dl><select><option>1<option>2</select>",
         PAGE("", "<dl><dt>a</dt><dd>b</dd><dt>c</dt></dl><select><option>1</option>"
                  "<option>2</option></select>")},
        {"<table><thead><tr><th>a<tbody><tr><td>b<td><table><tr><td>c</table>d<tr><td>e</table>f",
         PAGE("", "<table><thead><tr><th>a</th></tr></thead><tbody><tr><td>b</td><td><table><tr>"
                  "<td>c</td></tr></table>d</td></tr><tr><td>e</td></tr></tbody></table>f")},
        {"<h2>a<h3>b</h3></h2><a href=1>c<a href=2>d</a>",
         PAGE("", "<h2>a<h3>b</h3></h2><a href=\"1\">c</a><a href=\"2\">d</a>")},
        /* an end that has no start, or that is in the way of others */
        {"<div><td>a</div>b</td></section></table>c", PAGE("", "<div><td>ab</td>c</div>")},
        {"<table><tr><td><div>a</table>b</div>c", PAGE("", "<table><tr><td><div>a</div></td></tr>"
                                                           "</table>bc")},
        {"<b><i>a</b>b</i>c", PAGE("", "<b><i>a</i></b>bc")},
        {"<div><template><p>a</div><p>b</template>c",
         PAGE("", "<div><template><p>a</p><p>b</p></template>c</div>")},
        /* text that has no elements */
        {"<style>a > b { c: '</p>' }</style>x", PAGE("<style>a > b { c: '</p>' }</style>", "x")},
        {"<script>if (1 < 2 && 3) '<b>' </SCRIPT >x",
         PAGE("<script>if (1 < 2 && 3) '<b>' </script>", "x")},
        {"<textarea> <b>&lt;</b>\n</textarea><title>a<b>&amp;</title>",
         PAGE("", "<textarea> &lt;b&gt;&lt;&lt;/b&gt;\n</textarea><title>a&lt;b&gt;&amp;</title>")},
        {"<body><svg><a/><svg><b></svg></svg>x<svg width=1 />y",
         PAGE("", "<svg><a/><svg><b></svg></svg>x<svg width=\"1\"></svg>y")},
        {"<body><noscript><p>a</noscript>b", PAGE("", "<noscript><p>a</noscript>b")},
        /* remarks */
        {"a<!--b-->c<!---->d<!-->e<!--->f<!-- > -- -->g", PAGE("", "a<!--b-->cdef<!-- > -- -->g")},
        {"a<?php 1 ?>b<!x>c<![CDATA[d]]>e", PAGE("", "abce")},
        /* what the page breaks off in */
        {"<p>a<b", PAGE("", "<p>a</p>")},
        {"<p a='b", PAGE("", "")},
        {"<p>a</", PAGE("", "<p>a</p>")},
        {"a<!-- b", PAGE("", "a")},
        {"a&am", PAGE("", "a&amp;am")},
        {"<style>a{", PAGE("<style>a{</style>", "")},
    };
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++)
        for (size_t piece = 1; piece < 200; piece = piece * 3 + 1)
            for (int kept = 0; kept < 2; kept++) {
                const char *html = pairs[i][0];
                char *got = shown(html, strlen(html), piece, 32768, kept ? &host : &saving, true);
                CHECK(!strcmp(got, pairs[i][1]));
                if (strcmp(got, pairs[i][1]) && told++ < 5)
                    printf("%s\n  gives %s\n  want  %s\n", html, got, pairs[i][1]);
                /* What was written means the same. */
                char *again = shown(got, strlen(got), 99, 32768, &host, true);
                CHECK(!strcmp(again, got));
                if (strcmp(again, got) && told++ < 5)
                    printf("%s\n  gives the second time %s\n", got, again);
                free(again);
                free(got);
            }
}

/* A script takes away what is open while the rest of the page is still to come. */
static void test_taken(void)
{
    static const char *const pairs[][2] = {
        {"<title>a</title><script>document.head.remove()</script><meta x><p>b",
         PAGE("", "<p>b</p>")},
        {"<script>document.head.remove()</script> b", PAGE("", " b")},
        {"<script>document.head.remove()</script>", PAGE("", "")},
        {"<script>document.body || document.documentElement.remove()</script><title>a</title><p>b",
         PAGE("", "<p>b</p>")},
        {"<script>const d = document; "
         "d.createElement('div').append(d.head)</script><style></style>b",
         PAGE("", "b")},
        {"<script>document.documentElement.innerHTML = ''</script><link><p>b",
         PAGE("", "<p>b</p>")},
        {"<body>a<script>document.body.remove()</script><p>b</p><body x>c",
         "<html><head></head></html>"},
        {"<body><div>a<script>document.documentElement.remove()</script><p>b</div>c", ""},
        {"<div><p>a<script>document.querySelector('div').remove()</script>b</p>c</div>d",
         PAGE("", "d")},
    };
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++)
        for (size_t piece = 1; piece < 200; piece = piece * 3 + 1) {
            char *got = shown(pairs[i][0], strlen(pairs[i][0]), piece, 65536, &host, false);
            CHECK(!strcmp(got, pairs[i][1]));
            if (strcmp(got, pairs[i][1]) && piece == 1)
                printf("%s\n  gives %s\n  want  %s\n", pairs[i][0], got, pairs[i][1]);
            free(got);
        }
}

static char *file(const char *name, const char *end, size_t *size)
{
    char path[200];
    snprintf(path, sizeof path, "tests/js/page/%s.%s", name, end);
    FILE *f = fopen(path, "rb");
    CHECK(f);
    if (!f)
        exit(1);
    char *text = calloc(1, 65536);
    *size = fread(text, 1, 65535, f);
    fclose(f);
    return text;
}

/* Each page of tests/js/page prints what its script finds, and then comes the page that it leaves,
 * as in the file beside it. */
static void test_pages(void)
{
    static const char *const names[] = {"nodes",  "attributes", "selectors",
                                        "events", "window",     "requests"};
    static const size_t pieces[] = {1, 50, 4096};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        size_t size, length;
        char *html = file(names[i], "html", &size), *want = file(names[i], "txt", &length);
        for (size_t j = 0; j < sizeof pieces / sizeof *pieces; j++) {
            char *got = shown(html, size, pieces[j], j ? BLOCK : 65536, j ? &saving : &host, false);
            CHECK(!strcmp(got, want));
            if (strcmp(got, want))
                printf("%s by %zu bytes gives\n%s\n", names[i], pieces[j], got);
            free(got);
        }
        free(html);
        free(want);
    }
}

/* What a script does that the browser stops at any moment, or that has too little memory, leaves a
 * page that can be written. */
static void test_halfway(void)
{
    static const char *const names[] = {"nodes", "attributes", "events", "window", "requests"};
    char *made;
    size_t length, size;
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        char *html = file(names[i], "html", &size);
        for (uint32_t bytes = 8192; bytes < 80000; bytes += 1032) {
            page_t page = {.html = html, .size = size, .out = open_memstream(&made, &length)};
            js_vm_t *vm = begin(&page, 4096, bytes, &saving);
            for (int turns = 0; vm && turns < 300; turns++) {
                const js_state_t went = js_run(vm, 7);
                CHECK(js_check(vm));
                CHECK(turns % 8 || js_write(vm, turns & 8));
                CHECK(js_check(vm));
                if (went == JS_DEAD)
                    break;
                if (went == JS_RAN)
                    js_forward(vm, js_wait(vm) < 0 ? 0 : js_wait(vm));
            }
            end(&page);
            free(made);
        }
        free(html);
    }
}

/* What the reader of a page clicks on. */
static void test_clicks(void)
{
    static const char html[] =
        "<title>t</title><a href=1 onclick='print(1); return false'><b>1</b></a><p id=p>2</p>"
        "<script>const p = document.querySelector('p'); "
        "p.addEventListener('click', e => {print(e.type, e.target === p); "
        "setTimeout(() => print('later'), 5)})</script><a onclick='throw 3'>3</a>";
    static const struct {
        uint32_t element;
        const char *type, *prints;
        bool is, prevented;
    } clicks[] = {
        {4, "click", "1\n", true, true},
        {5, "click", "1\n", true, true},
        {6, "click", "click true\nlater\n", true, false},
        {6, "none", "", true, false},
        {7, "click", "! 3\n", true, false},
        {0, "click", "", true, false},
        {8, "click", "", false, false},
        {5, "click", "1\n", true, true},
    };
    char *made;
    size_t length;
    page_t page = {.html = html, .size = sizeof html - 1, .out = open_memstream(&made, &length)};
    js_vm_t *vm = begin(&page, 4096, 32768, &host);
    CHECK(vm);
    run(vm, &page, true);
    for (size_t i = 0; i < sizeof clicks / sizeof *clicks; i++) {
        fflush(page.out);
        const size_t before = length;
        CHECK(js_event(vm, clicks[i].element, clicks[i].type) == clicks[i].is);
        run(vm, &page, true);
        fflush(page.out);
        CHECK(!strcmp(made + before, clicks[i].prints));
        if (strcmp(made + before, clicks[i].prints))
            printf("click %zu gives %s\n", i, made + before);
        CHECK(!clicks[i].is || js_prevented(vm) == clicks[i].prevented);
    }
    end(&page);
    free(made);
}

/* What the web sends can be anything, and is asked for once. */
static void test_requests(void)
{
#define FETCH(what)                                                                                \
    "<script>fetch('x').then(r => r." what ").then(print, e => print(e.name))</script>"
#define LETTERS "text().then(t => [t.length, ...[...t].map(c => c.charCodeAt(0))].join())"
#define BODY(letters)                                                                              \
    .text = letters "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0",            \
    .size = sizeof letters - 1
    static const struct {
        const char *html;
        js_got_t answer;
        const char *prints;
    } cases[] = {
        {FETCH(LETTERS), {BODY("ab")}, "2,97,98\n"},
        {FETCH(LETTERS), {BODY("")}, "0\n"},
        {FETCH(LETTERS), {BODY("a")}, "1,97\n"},
        {FETCH(LETTERS), {BODY("a\0b")}, "3,97,0,98\n"},
        {FETCH(LETTERS), {BODY("\xef\xbb\xbf\xc5\xbc")}, "1,380\n"},
        {FETCH(LETTERS), {BODY("\xef\xbb\xbf")}, "0\n"},
        /* What broken letters mean is open, but it ends. The last one reads zeros. */
        {FETCH(LETTERS), {BODY("\xff a")}, "2,57154\n"},
        {FETCH(LETTERS), {BODY("a\xc5")}, "2,97,320\n"},
        {FETCH("json()"), {BODY("\xef\xbb\xbf 7 ")}, "7\n"},
        {FETCH("json()"), {BODY("")}, "SyntaxError\n"},
        {FETCH("json()"), {BODY("7\0")}, "SyntaxError\n"},
        {FETCH("json().then(v => v.a[1].length)"), {BODY("{\"a\": [1, \"\xc5\"]}")}, "1\n"},
        {FETCH("status"), {BODY("a"), .status = -1}, "-1\n"},
        {FETCH("headers.get('content-type')"), {BODY("a"), .type = "a/b"}, "a/b\n"},
        {FETCH("headers.get('content-type')"), {BODY("a"), .type = "x"}, "x\n"},
        {FETCH("headers.get('content-type').length"),
         {BODY("a"),
          .type =
              "a type that is longer than what the machine keeps of it, as nobody needs to know "
              "more than that about what comes"},
         "100\n"},
        {FETCH("status"), {.text = NULL, .size = (size_t)1 << 24}, "TypeError\n"},
    };
    char *made;
    size_t length;
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++)
        for (uint32_t bytes = 16384; bytes < BLOCK; bytes *= 3) {
            js_got_t answer = cases[i].answer;
            page_t page = {.html = cases[i].html, .size = strlen(cases[i].html), .answer = &answer};
            answer.type = answer.type ? answer.type : "";
            page.out = open_memstream(&made, &length);
            js_vm_t *vm = begin(&page, 4096, bytes, &host);
            CHECK(vm && !page.asked); /* only when all of the page is there */
            CHECK(run(vm, &page, true) && js_wait(vm) == -1);
            CHECK(page.asked == 1);
            end(&page);
            CHECK(!strcmp(made, cases[i].prints));
            if (strcmp(made, cases[i].prints))
                printf("request %zu gives %s", i, made);
            free(made);
        }
}

/* Without a host for them, and with more than there is room for. */
static void test_many_requests(void)
{
    static const js_host_t none = {.print = print};
    static const js_got_t answer = {BODY("[1, 2]"), .type = ""};
    static const struct {
        const char *html, *prints;
        const js_host_t *how;
        js_gets_t went;
        int asked;
    } cases[] = {
        {"<script>fetch('x').catch(e => print(e.message)); const x = new XMLHttpRequest(); "
         "x.open('GET', 'x'); x.onerror = () => print(x.status); x.send()</script>",
         "Failed to fetch\n0\n", &none, JS_GIVEN, 0},
        /* What is never heard of takes no memory. */
        {"<script>let n = 0; const f = () => {for (let i = 0; i < 99; i++) fetch(n).then(print); "
         "if (++n < 30) setTimeout(f); else print('end')}; f()</script>",
         "end\n", &host, JS_LATER, 99 * 30},
        {"<script>(async () => {let n = 0; for (let i = 0; i < 500; i++) n += (await (await "
         "fetch(i)).json()).length; print(n)})()</script>",
         "1000\n", &host, JS_GIVEN, 500},
        /* More than can wait at once */
        {"<script>let n = 0; setTimeout(() => print(n), 9); "
         "for (let i = 0; i < 300; i++) fetch(i).catch(e => {n++})</script>",
         "101\n", &host, JS_LATER, 199},
        {"<script>for (let i = 0; i < 1e9; i++) fetch(i).catch(e => {})</script>",
         "! out of memory\n", &host, JS_LATER, 200},
    };
    char *made;
    size_t length;
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        page_t page = {.html = cases[i].html, .size = strlen(cases[i].html)};
        page.answer = &answer;
        page.went = cases[i].went;
        page.out = open_memstream(&made, &length);
        js_vm_t *vm = begin(&page, 4096, BLOCK, cases[i].how);
        CHECK(vm && run(vm, &page, true) && js_wait(vm) == -1);
        CHECK(page.asked == cases[i].asked);
        end(&page);
        CHECK(!strcmp(made, cases[i].prints));
        if (strcmp(made, cases[i].prints))
            printf("requests %zu: %d asked, gives %s", i, page.asked, made);
        free(made);
    }
}

/* The text of an answer stays outside, so it can be larger than the block. */
static void test_large_answer(void)
{
    static const char html[] =
        "<script>fetch('x').then(async r => {const t = await r.clone().text(), v = await r.json(); "
        "print(t.length, t.at(-1), v.length, v[0].a, v[999].a)})</script>";
    enum { SIZE = 200000, EACH = SIZE / 1000 };
    char *text = calloc(1, SIZE + JS_PAD), *made;
    size_t length;
    memset(text, ' ', SIZE);
    for (int i = 0; i < 1000; i++)
        memcpy(text + i * EACH, i ? ",{\"a\":\"b\"" : "[{\"a\":\"c\"", 9);
    for (int i = 1; i < 1000; i++)
        text[i * EACH - 1] = '}';
    memcpy(text + SIZE - 2, "}]", 2);
    const js_got_t answer = {.text = text, .size = SIZE, .type = ""};
    page_t page = {.html = html, .size = sizeof html - 1, .answer = &answer};
    page.out = open_memstream(&made, &length);
    js_vm_t *vm = begin(&page, 4096, 65536, &host);
    CHECK(vm && run(vm, &page, true));
    end(&page);
    CHECK(!strcmp(made, "200000 ] 1000 c b\n"));
    if (strcmp(made, "200000 ] 1000 c b\n"))
        printf("the large answer gives %s", made);
    free(made);
    free(text);
}

int main(void)
{
    test_reading();
    test_taken();
    test_pages();
    test_halfway();
    test_clicks();
    test_requests();
    test_many_requests();
    test_large_answer();
    TEST_END();
}
