#pragma once

#include <stdint.h>

/* One placed buffer: its address and its bytes, whole words. A row of no
 * bytes ends the table. ram_table.c holds the product's. An image that links
 * ram_start.c with a table of its own clears that one instead. */
typedef struct {
    uintptr_t at;
    uint32_t bytes;
} s3_ram_buffer_t;
extern s3_ram_buffer_t s3_ram_buffers[];

/* From start.S, before anything of the plan is used: sets the cache sizes and
 * clears every buffer of the table. Restarts if the sizes did not take. */
void s3_ram_start(void);
