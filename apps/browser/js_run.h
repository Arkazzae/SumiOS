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

enum { JS_SOURCES = 64 }; /* with the library, which is the first */

typedef struct {
    void (*print)(void *of_host, const char *text, size_t size); /* print() of a script */
    uint32_t (*random)(void *of_host);                           /* to begin Math.random() with */
    double (*now)(void *of_host);            /* milliseconds since 1970, or NaN */
    int (*zone)(void *of_host, int64_t utc); /* minutes ahead of UTC at so many seconds */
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

/* Why the last script failed, as text that ends with 0. */
void js_why(js_vm_t *vm, char *out, size_t size);

typedef struct {
    uint32_t block, used, most; /* bytes. most: lived behind a collection */
    uint32_t collections, compiled, names;
} js_usage_t;
js_usage_t js_usage(js_vm_t *vm);
