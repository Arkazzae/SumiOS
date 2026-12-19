#include "player/ring.h"

#include <string.h>

_Static_assert(!(PLAYER_RING & (PLAYER_RING - 1)) &&
                   !(PLAYER_RING_SMALL & (PLAYER_RING_SMALL - 1)) &&
                   PLAYER_RING_SMALL >= PLAYER_RING_START,
               "both rings must wrap with the counters and hold the initial buffer");

size_t player_ring_room(player_ring_t *r, uint8_t **at)
{
    uint32_t in = atomic_load_explicit(&r->in, memory_order_relaxed);
    uint32_t out = atomic_load_explicit(&r->out, memory_order_acquire);
    uint32_t offset = in & (r->capacity - 1);
    size_t free = r->capacity - (in - out), end = r->capacity - offset;
    *at = r->data + offset;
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
    uint32_t offset = out & (r->capacity - 1);
    size_t n = in - out < size ? in - out : size, first = r->capacity - offset;
    first = n < first ? n : first;
    memcpy(to, r->data + offset, first);
    memcpy((uint8_t *)to + first, r->data, n - first);
    atomic_store_explicit(&r->out, out + (uint32_t)n, memory_order_release);
    return n;
}

void player_ring_clear(player_ring_t *r)
{
    atomic_store_explicit(&r->out, atomic_load_explicit(&r->in, memory_order_acquire),
                          memory_order_release);
}
