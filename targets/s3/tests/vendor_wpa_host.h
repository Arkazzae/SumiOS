/* What the supplicant finds below it, for host tests: a heap that counts, a
 * clock that a test moves, random numbers that repeat from run to run, and
 * the table of functions of vendor/osi.h as far as the supplicant uses it. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    size_t used, peak;          /* bytes, as vendor/heap.c would count them */
    unsigned blocks;
} wpa_heap_t;
extern wpa_heap_t wpa_heap;
/* The n-th request from now on fails, 0 for none. */
extern unsigned wpa_heap_fails;

/* Runs the timers that end within that time. */
void wpa_spend(uint32_t ms);

/* What the random generator does. A stuck one gives the same word for ever. */
extern bool wpa_random_stuck;
void wpa_random_seed(uint64_t seed);
