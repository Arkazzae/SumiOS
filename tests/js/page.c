/* page [options] PAGE [SCRIPT]: reads a page, runs its scripts and writes the page that they leave,
 * as the browser does. A script of the page comes from the file with its name beside it, and one
 * with the address `script.js` is SCRIPT. What scripts print comes first.
 *
 *   -b BYTES  the size of the block     -c BYTES  how much of the page comes at once
 *   -q        without the page          -a        with its scripts
 *   -k        all of the page in the block          -u        how much memory it took
 *   -t TURNS  so many js_run(1000), and then a script is endless */
#define _GNU_SOURCE
#include "js_run.h"
#include "stress.h"
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *script, *folder;
    char *page;
    size_t size;
} files_t;

static void print(void *of, const char *text, size_t size)
{
    (void)of;
    fwrite(text, 1, size, stdout);
}

static double now(void *of)
{
    (void)of;
    return 1798797600123;
}

static char *source(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    *size = (size_t)ftell(f);
    rewind(f);
    size_t whole = (*size + 32 + 15) & ~(size_t)15;
    char *src = aligned_alloc(16, whole);
    memset(src, 0, whole);
    if (fread(src, 1, *size, f) != *size)
        exit(2);
    fclose(f);
    return src;
}

static const char *script(void *of, const char *address, size_t n, size_t *size)
{
    const files_t *files = of;
    char path[1000];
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

static uint32_t turns = 20000;

static bool run(js_vm_t *vm)
{
    bool well = true;
    for (uint32_t left = turns; left--;) {
        js_state_t went = js_run(vm, 1000);
        char why[200];
        if (went == JS_RAN)
            return well;
        if (went == JS_PAUSED)
            continue;
        js_why(vm, why, sizeof why);
        printf("! %s\n", why);
        well = false;
    }
    puts("! endless");
    exit(1);
}

int main(int argc, char **argv)
{
    js_host_t host = {.print = print, .now = now, .script = script, .write = put, .copy = copy};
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
    if (i == argc || !(files.page = source(argv[i], &files.size)))
        return 2;
    static char folder[500];
    snprintf(folder, sizeof folder, "%s", argv[i]);
    files.folder = dirname(folder);
    files.script = argv[i + 1];
    static void *mem;
    mem = aligned_alloc(16, (block + 15) & ~(size_t)15);
    memset(mem, 0xaa, block);
    js_vm_t *vm = js_start(mem, block, &host, &files);
    if (!vm || !js_page(vm, "https://example.org/a/page.html?q=1#top")) {
        puts("! no room");
        return 1;
    }
    const char *at = files.page, *const end = at + files.size;
    while (at < end) {
        const char *stop = (size_t)(end - at) < piece ? end : at + piece;
        js_state_t went = js_read(vm, &at, stop);
        if (went == JS_FAILED) {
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
