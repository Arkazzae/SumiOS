/* The memory of a closed radio driver, apart from the system's. It has no
 * end that grows: what does not fit is refused, and the driver has to live
 * with it. Best fit, 4 bytes per block, aligned to 4 like the DMA needs.
 *
 * The region belongs to one CPU. Every call masks the interrupts, so it may
 * come from one. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t size;              /* bytes to give away, headers included */
    uint32_t used, peak;        /* now, and the most so far */
    uint32_t blocks;
    uint32_t largest;           /* free block */
    uint32_t refused;           /* requests that did not fit */
    uint32_t most_refused;      /* the largest of them */
    uint32_t damaged;           /* frees of what was no block */
} vk_heap_facts_t;

/* Up to three regions. Zeroes nothing. */
void vk_heap_init(void);
bool vk_heap_add(void *base, size_t size);
void *vk_malloc(size_t size);
void *vk_calloc(size_t n, size_t size);
void *vk_realloc(void *p, size_t size);
void vk_free(void *p);
/* Bytes that are free, in whatever pieces. */
uint32_t vk_heap_free(void);
void vk_heap_facts(vk_heap_facts_t *out);
/* Walks all blocks. False when a header does not fit its neighbours. */
bool vk_heap_check(void);
