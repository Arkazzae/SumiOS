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
    char *source[8]; /* of its scripts that come from files */
    int sources;
    int32_t clock; /* what it waited for its timers */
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
    char path[200];
    snprintf(path, sizeof path, "tests/js/page/%.*s", (int)n, address);
    FILE *f = memchr(address, '/', n) ? NULL : fopen(path, "rb");
    if (!f)
        return NULL;
    CHECK(page->sources < 8);
    char *text = aligned_alloc(16, 4096);
    memset(text, 0, 4096);
    *size = fread(text, 1, 4000, f);
    fclose(f);
    return page->source[page->sources++] = text;
}

static void go(void *of, const char *address, size_t n, uint32_t form)
{
    const page_t *page = of;
    if (address)
        fprintf(page->out, "> %.*s\n", (int)n, address);
    else
        fprintf(page->out, "> form %u\n", form);
}

#define CALLS .print = print, .now = now, .write = put, .entity = entity, .script = script, .go = go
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
    static const char *const names[] = {"nodes", "attributes", "selectors", "events", "window"};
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
    static const char *const names[] = {"nodes", "attributes", "events", "window"};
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

int main(void)
{
    test_reading();
    test_pages();
    test_halfway();
    test_clicks();
    TEST_END();
}
