#include "player/ring.h"

#include <string.h>

#define MASK (PLAYER_RING - 1u)

size_t player_ring_room(player_ring_t *r, uint8_t **at)
{
    uint32_t in = atomic_load_explicit(&r->in, memory_order_relaxed);
    uint32_t out = atomic_load_explicit(&r->out, memory_order_acquire);
    size_t free = PLAYER_RING - (in - out), end = PLAYER_RING - (in & MASK);
    *at = r->data + (in & MASK);
    return free < end ? free : end;
}

void player_ring_wrote(player_ring_t *r, size_t size)
{
    uint32_t in = atomic_load_explicit(&r->in, memory_order_relaxed);
    atomic_store_explicit(&r->in, in + (uint32_t)size, memory_order_release);
}

size_t player_ring_read(player_ring_t *r, void *to, size_t size)
{
    uint32_t out = atomic_load_explicit(&r->out, memory_order_relaxed);
    uint32_t in = atomic_load_explicit(&r->in, memory_order_acquire);
    size_t n = in - out < size ? in - out : size, first = PLAYER_RING - (out & MASK);
    first = n < first ? n : first;
    memcpy(to, r->data + (out & MASK), first);
    memcpy((uint8_t *)to + first, r->data, n - first);
    atomic_store_explicit(&r->out, out + (uint32_t)n, memory_order_release);
    return n;
}

void player_ring_clear(player_ring_t *r)
{
    atomic_store_explicit(&r->out, atomic_load_explicit(&r->in, memory_order_acquire),
                          memory_order_release);
}
