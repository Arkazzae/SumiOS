/* The sound between the network and the decoder: one task writes, another reads, no lock.
 *
 * 32 KB is 2 s at 128 kbit/s and 1.4 s at 192. Servers send several seconds at once when a
 * stream starts, so it is full at once. Then it only has to bridge stalls of a connection that
 * stays up: a lost packet sent again, a flash erase that stops everything in flash for 43 ms per
 * 64 KB, a slow card. A gap longer than that is a lost connection, and the player connects again
 * at the live point instead of waiting. */
#pragma once

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PLAYER_RING = 32768,       /* A power of two. */
    PLAYER_RING_SMALL = 16384, /* When a full ring does not fit beside the decoder or TLS. */
    PLAYER_RING_START = 12288, /* Enough to start playing: 0.75 s at 128 kbit/s. */
};

typedef struct {
    _Atomic uint32_t in, out; /* Bytes ever written and read. They wrap together. */
    uint32_t capacity; /* PLAYER_RING or PLAYER_RING_SMALL. Fixed while either task uses it. */
    uint8_t *data;
} player_ring_t;

static inline size_t player_ring_used(player_ring_t *r)
{
    return atomic_load_explicit(&r->in, memory_order_acquire) -
           atomic_load_explicit(&r->out, memory_order_acquire);
}

/* For the writer: where the free space starts, and how much of it is in one piece. */
size_t player_ring_room(player_ring_t *r, uint8_t **at);

/* For the writer: `size` bytes at the place player_ring_room gave are now in the ring. */
void player_ring_wrote(player_ring_t *r, size_t size);

/* For the reader: copies up to `size` bytes out, and returns how many. */
size_t player_ring_read(player_ring_t *r, void *to, size_t size);

/* For the reader: drops what is in the ring. The writer must have stopped for the old source. */
void player_ring_clear(player_ring_t *r);
