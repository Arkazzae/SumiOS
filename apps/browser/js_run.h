/* A machine that runs JavaScript in one block of memory. js_engine.md describes it.
 *
 * The caller gives the block, and the sources as memory that only gets read and that stays as long
 * as the machine: on the chip that can be flash. Nothing here allocates, and nothing calls itself,
 * so a script cannot reach the stack of the chip. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint32_t js_value_t;
typedef struct js_vm js_vm_t;

/* So many sources can be there at once, with the library. One that nothing uses any more goes. */
enum { JS_SOURCES = 48 };

typedef struct {
    void (*print)(void *of_host, const char *text, size_t size); /* print() of a script */
    uint32_t (*random)(void *of_host);                           /* to begin Math.random() with */
    double (*now)(void *of_host);            /* milliseconds since 1970, or NaN */
    int (*zone)(void *of_host, int64_t utc); /* minutes ahead of UTC at so many seconds */
    /* The rest is for pages. The source of the script at an address, which is as the page has it,
     * in memory as js_load wants it, or NULL when there is none. */
    const char *(*script)(void *of_host, const char *address, size_t n, size_t *size);
    /* Puts the text of a script of the page where js_load can use it, such as in flash. NULL: it
     * stays in the block. */
    const char *(*keep)(void *of_host, const char *text, size_t size);
    /* What js_write writes: text, and `size` bytes of the page from `at` on, as js_read got them.
     * Without `copy` the block holds the whole page. */
    bool (*write)(void *of_host, const char *text, size_t size);
    bool (*copy)(void *of_host, uint32_t at, uint32_t size);
    /* The letter of an &entity; other than amp, lt, gt, quot, apos and nbsp, or 0. */
    uint32_t (*entity)(void *of_host, const char *name);
} js_host_t;

/* Makes a machine in `block`, which starts at a multiple of 8. NULL when it is too small. */
js_vm_t *js_start(void *block, size_t size, const js_host_t *host, void *of_host);

/* Takes a script to run next, as js_parse wants it: at a multiple of 16, with JS_PAD zero bytes
 * behind it. False when there are too many. */
bool js_load(js_vm_t *vm, const char *src, size_t size, bool module);

typedef enum {
    JS_RAN,    /* the script came to its end */
    JS_PAUSED, /* the steps are used up. Call js_run again to go on. */
    JS_FAILED  /* it threw something that nobody caught, or has to stop */
} js_state_t;
/* Runs at most about `steps` calls and turns of loops. Behind the script comes what its promises
 * left to do, each as a small script of its own: when one of them fails, call it again for the
 * others. With nothing to do it says JS_RAN. */
js_state_t js_run(js_vm_t *vm, uint32_t steps);

/* --- A page --- */

/* Begins an empty page. False when there is no room. */
bool js_page(js_vm_t *vm, const char *address);
/* Reads HTML up to `end` and moves *html on. JS_PAUSED: a script comes before the rest, so call
 * js_run until it says JS_RAN, and then this again. JS_FAILED: the page does not fit. */
js_state_t js_read(js_vm_t *vm, const char **html, const char *end);
/* The HTML is over. js_run then goes on with what waited for that. False when there is no room. */
bool js_read_end(js_vm_t *vm);
/* Writes the page as HTML. Without `scripts` it leaves them out with what is in `noscript`, as both
 * are of no use behind them. */
bool js_write(js_vm_t *vm, bool scripts);

/* Why the last script failed, as text that ends with 0. */
void js_why(js_vm_t *vm, char *out, size_t size);

typedef struct {
    uint32_t block, used, most; /* bytes. most: lived behind a collection */
    uint32_t collections, compiled, names;
} js_usage_t;
js_usage_t js_usage(js_vm_t *vm);
