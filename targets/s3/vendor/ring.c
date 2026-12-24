#include "ring.h"
#include <string.h>

#define LOAD(p) __atomic_load_n(p, __ATOMIC_ACQUIRE)
#define STORE(p, v) __atomic_store_n(p, v, __ATOMIC_RELEASE)

void vh_ring_init(vh_ring_t *r, void *data, uint32_t size)
{
    *r = (vh_ring_t){.data = data, .size = size};
}

static uint32_t put(vh_ring_t *r, uint32_t at, const void *from, uint32_t n)
{
    uint32_t i = at & (r->size - 1), first = r->size - i;
    if (first > n)
        first = n;
    if (first)
        memcpy(r->data + i, from, first);
    if (n > first)
        memcpy(r->data, (const uint8_t *)from + first, n - first);
    return at + n;
}

static uint32_t get(vh_ring_t *r, uint32_t at, uint8_t *to, uint32_t n)
{
    uint32_t i = at & (r->size - 1), first = r->size - i;
    if (first > n)
        first = n;
    memcpy(to, r->data + i, first);
    memset(r->data + i, 0, first);
    memcpy(to + first, r->data, n - first);
    memset(r->data, 0, n - first);
    return at + n;
}

bool vh_push(vh_ring_t *r, const void *a, unsigned na, const void *b, unsigned nb)
{
    unsigned n = na + nb;
    uint32_t head = r->head;
    if (!n || n > VH_PACKET || r->size - (head - LOAD(&r->tail)) < VH_OVERHEAD + n) {
        STORE(&r->refused, r->refused + 1);
        return false;
    }
    uint8_t size[VH_OVERHEAD] = {(uint8_t)n, (uint8_t)(n >> 8)};
    head = put(r, head, size, VH_OVERHEAD);
    head = put(r, head, a, na);
    head = put(r, head, b, nb);
    STORE(&r->head, head);
    return true;
}

unsigned vh_pop(vh_ring_t *r, uint8_t to[VH_PACKET])
{
    uint32_t tail = r->tail;
    if (LOAD(&r->head) == tail)
        return 0;
    uint8_t size[VH_OVERHEAD];
    tail = get(r, tail, size, VH_OVERHEAD);
    unsigned n = size[0] | size[1] << 8;
    if (n > VH_PACKET)          /* only if somebody else wrote here */
        n = VH_PACKET;
    tail = get(r, tail, to, n);
    STORE(&r->tail, tail);
    return n;
}

bool vh_waiting(const vh_ring_t *r) { return LOAD(&r->head) != r->tail; }
uint32_t vh_refused(const vh_ring_t *r) { return LOAD(&r->refused); }
