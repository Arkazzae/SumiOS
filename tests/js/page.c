/* page [options] PAGE [SCRIPT]: reads a page, runs its scripts and writes the page that they leave,
 * as the browser does. A script of the page comes from the file with its name beside it, and one
 * with the address `script.js` is SCRIPT. What scripts print comes first.
 *
 *   -b BYTES  the size of the block     -c BYTES  how much of the page comes at once
 *   -q        without the page          -a        with its scripts
 *   -k        all of the page in the block          -u        how much memory it took
 *   -t TURNS  so many js_run(1000), and then a script is endless
 *   -l LIST   PAGE is an address, and LIST says in which file each address is: "ADDRESS FILE" */
#define _GNU_SOURCE
#include "js_run.h"
#include "stress.h"
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *script, *folder, *list, *address;
    char *page;
    size_t size;
} files_t;

static void print(void *of, const char *text, size_t size)
{
    (void)of;
    fwrite(text, 1, size, stdout);
}

static char *source(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    *size = (size_t)ftell(f);
    rewind(f);
    size_t whole = (sizeof(char *) + *size + 32 + 15 + 15) & ~(size_t)15;
    static char *last; /* Each one knows the one before, as they stay until the end. */
    char *src = aligned_alloc(16, whole);
    memset(src, 0, whole);
    *(char **)(void *)(src + whole - 16) = last;
    last = src;
    if (fread(src, 1, *size, f) != *size)
        exit(2);
    fclose(f);
    return src;
}

/* The file of an address that stands on the page `base`, as the list says it. */
static char *listed(const char *list, const char *base, const char *href, size_t n, size_t *size)
{
    char address[2000], line[3000];
    const char *host = strstr(base, "//") + 2;
    size_t keep = n && *href == '/' ? strcspn(host, "/?#") : strcspn(host, "?#");
    while (n && *href != '/' && keep && host[keep - 1] != '/' && memchr(host, '/', keep))
        keep--;
    const bool whole = n > 8 && !memcmp(href, "https://", 8);
    keep = whole ? 0 : n > 2 && !memcmp(href, "//", 2) ? 6 : keep + (size_t)(host - base);
    const char *slash = n && !strchr(host, '/') && *href != '/' ? "/" : "";
    snprintf(address, sizeof address, "%.*s%s%.*s", (int)keep, base, slash, (int)n, href);
    address[strcspn(address, "#")] = 0;
    for (char *dots; !whole && (dots = strstr(address + 8, "/./"));)
        memmove(dots, dots + 2, strlen(dots + 2) + 1);
    for (char *dots; !whole && (dots = strstr(address + 8, "/../"));) {
        char *up = dots;
        while (up > address + 8 && *--up != '/')
            ;
        memmove(up, dots + 3, strlen(dots + 3) + 1);
    }
    FILE *f = fopen(list, "r");
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        char *path = strchr(line, ' ');
        if (path && (size_t)(path - line) == strlen(address) &&
            !memcmp(line, address, strlen(address))) {
            fclose(f);
            return source(path + 1, size);
        }
    }
    if (f)
        fclose(f);
    printf("? %s\n", address);
    return NULL;
}

static const char *script(void *of, const char *address, size_t n, size_t *size)
{
    const files_t *files = of;
    char path[1000];
    if (files->list)
        return listed(files->list, files->address, address, n, size);
    if (files->script && n == 9 && !memcmp(address, "script.js", 9))
        return source(files->script, size);
    if (!n || n > 200 || memchr(address, '/', n))
        return NULL;
    snprintf(path, sizeof path, "%s/%.*s", files->folder, (int)n, address);
    return source(path, size);
}

static bool copy(void *of, uint32_t at, uint32_t size)
{
    const files_t *files = of;
    if (at > files->size || size > files->size - at)
        abort();
    fwrite(files->page + at, 1, size, stdout);
    return true;
}

static bool put(void *of, const char *text, size_t size)
{
    print(of, text, size);
    return true;
}

/* A file beside the page for an address in its folder, and 404 when there is none. What has `later`
 * in its address comes the next time, and another computer cannot be reached. */
static js_gets_t get(void *of, const char *address, size_t n, js_got_t *got)
{
    static const char near[] = "https://example.org/a/";
    const files_t *files = of;
    const size_t skip = sizeof near - 1;
    char path[1000];
    printf("< %.*s\n", (int)n, address);
    if (files->list || memmem(address, n, "later", 5))
        return JS_LATER;
    if (n <= skip || n > 200 || memcmp(address, near, skip))
        return JS_BROKEN;
    snprintf(path, sizeof path, "%s/%.*s", files->folder, (int)(n - skip), address + skip);
    path[strcspn(path, "?")] = 0;
    got->text = source(path, &got->size);
    got->status = got->text ? 200 : 404;
    got->type = strstr(path, ".json") ? "application/json; charset=utf-8" : "";
    return JS_GIVEN;
}

static uint32_t turns = 20000;
static int32_t clock_; /* what the page waited for its timers */
static bool over;      /* All of it was read. */

static double now(void *of)
{
    (void)of;
    return 1798797600123 + clock_;
}

static void go(void *of, const char *address, size_t n, uint32_t form)
{
    (void)of;
    if (address)
        printf("> %.*s\n", (int)n, address);
    else
        printf("> form %u\n", form);
}

static bool run(js_vm_t *vm)
{
    bool well = true;
    for (uint32_t left = turns; left--;) {
        js_state_t went = js_run(vm, 1000);
        char why[200];
        if (went == JS_RAN) {
            const int32_t wait = over ? js_wait(vm) : -1;
            if (wait < 0 || (clock_ += wait) > 3000)
                return well;
            js_forward(vm, wait);
            continue;
        }
        if (went == JS_PAUSED)
            continue;
        js_why(vm, why, sizeof why);
        printf("! %s\n", why);
        if (went == JS_DEAD)
            return false;
        well = false;
    }
    puts("! endless");
    exit(1);
}

int main(int argc, char **argv)
{
    js_host_t host = {.print = print,
                      .now = now,
                      .script = script,
                      .write = put,
                      .copy = copy,
                      .go = go,
                      .get = get};
    uint32_t block = 200 * 1024, piece = 4096;
    bool quiet = false, scripts = false, usage = false;
    static files_t files; /* static, as it stays until the end, and so does `mem` */
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; i++) {
        uint32_t *number = NULL;
        switch (argv[i][1]) {
        case 'q':
            quiet = true;
            break;
        case 'a':
            scripts = true;
            break;
        case 'u':
            usage = true;
            break;
        case 'k':
            host.copy = NULL;
            break;
        case 'b':
            number = &block;
            break;
        case 'c':
            number = &piece;
            break;
        case 't':
            number = &turns;
            break;
        case 'l':
            files.list = argv[++i];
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
        if (number && i + 1 < argc)
            *number = (uint32_t)strtoul(argv[++i], NULL, 10);
    }
    if (i >= argc)
        return 2;
    files.address = files.list ? argv[i] : "https://example.org/a/page.html?q=1#top";
    files.page =
        files.list ? listed(files.list, argv[i], "", 0, &files.size) : source(argv[i], &files.size);
    if (!files.page)
        return 2;
    static char folder[500];
    snprintf(folder, sizeof folder, "%s", argv[i]);
    files.folder = dirname(folder);
    files.script = argv[i + 1];
    static void *mem;
    mem = aligned_alloc(16, (block + 15) & ~(size_t)15);
    memset(mem, 0xaa, block);
    js_vm_t *vm = js_start(mem, block, &host, &files);
    if (!vm || !js_page(vm, files.address)) {
        puts("! no room");
        return 1;
    }
    const char *at = files.page, *const end = at + files.size;
    while (at < end) {
        const char *stop = (size_t)(end - at) < piece ? end : at + piece;
        js_state_t went = js_read(vm, &at, stop);
        if (went == JS_DEAD) {
            printf("! the page does not fit: %zu of %zu bytes\n", (size_t)(at - files.page),
                   files.size);
            return 1;
        }
        if (went == JS_PAUSED)
            run(vm);
    }
    if (usage) {
        js_usage_t u = js_usage(vm);
        fprintf(stderr, "read: %u bytes used, at most %u, %u collections, %u names\n", u.used,
                u.most, u.collections, u.names);
    }
    if (!js_read_end(vm)) {
        puts("! the page does not fit");
        return 1;
    }
    over = true;
    run(vm);
    if (!quiet && !js_write(vm, scripts))
        return 1;
    if (usage) {
        js_usage_t u = js_usage(vm);
        fprintf(stderr, "ran: %u bytes used, at most %u, %u collections, %u functions compiled\n",
                u.used, u.most, u.collections, u.compiled);
    }
    return 0;
}
