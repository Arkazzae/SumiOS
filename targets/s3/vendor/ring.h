/* Whole packets from one CPU to the other, without a lock. One side only
 * pushes, the other only pops, and each writes one index alone.
 *
 * What it relies on: the bytes lie in internal RAM, which the data cache of
 * this chip leaves out, so both CPUs see one memory. The side that pushes
 * writes the bytes first and `head` last, with release order; the side that
 * pops reads `head` with acquire order before the bytes. The same holds for
 * `tail` the other way round: room is only used again after its bytes were
 * read. On the Xtensa both come down to a memw between the two accesses.
 * Packets keep their order. That is all the order there is between the CPUs. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    VH_PACKET = 260,            /* the longest: an HCI packet with its type byte */
    VH_OVERHEAD = 2,            /* bytes in the ring besides the packet's own */
};

typedef struct {
    uint8_t *data;
    uint32_t size;              /* a power of two */
    uint32_t head;              /* bytes ever pushed */
    uint32_t tail;              /* bytes ever popped */
    uint32_t refused;           /* packets that did not fit, counted by the pushing side */
} vh_ring_t;

/* Before either side uses it. */
void vh_ring_init(vh_ring_t *r, void *data, uint32_t size);
/* One packet out of two parts. False without room, then nothing is pushed. */
bool vh_push(vh_ring_t *r, const void *a, unsigned na, const void *b, unsigned nb);
/* The size of the next packet, 0 without one. Its bytes in the ring are
 * cleared: some of them are keys. */
unsigned vh_pop(vh_ring_t *r, uint8_t to[VH_PACKET]);
/* For the side that pops. */
bool vh_waiting(const vh_ring_t *r);
uint32_t vh_refused(const vh_ring_t *r);
