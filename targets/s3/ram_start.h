#pragma once

#include <stdint.h>

/* One range to clear, of one or more placed buffers: its address and its
 * bytes, whole words. A row of no bytes ends the table. ram_table.c holds
 * the product's. An image that links ram_start.c with a table of its own
 * clears that one instead. */
typedef struct {
    uintptr_t at;
    uint32_t bytes;
} s3_ram_buffer_t;
extern s3_ram_buffer_t s3_ram_buffers[];

/* From start.S, before anything of the plan is used: sets the cache sizes and
 * clears every row of the table. Restarts if the sizes did not take. */
void s3_ram_start(void);

/* From start.S right after it: copies the code of SRAM0 there, from the
 * mapped payload, and restarts if a word does not hold. Nothing of SRAM0 may
 * run before it has returned. */
void s3_sram0_load(void);
