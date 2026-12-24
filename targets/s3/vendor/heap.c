#include "heap.h"
#include "kernel.h"
#include <string.h>

/* A block starts with its size, whose low bits say whether it and the one
 * before it are taken. A free one also has two links and its size once more
 * in its last word, where the next block finds it. */
typedef uintptr_t word_t;       /* 4 bytes on the chip, as wide as the links */
typedef struct block {
    word_t size;
    struct block *next, *back;  /* free blocks only */
} block_t;

enum {
    TAKEN = 1, BEFORE_TAKEN = 2, FLAGS = 3,
    WORD = sizeof(word_t),
    LEAST = sizeof(block_t) + WORD,
    REGIONS = 3,
};

static struct {
    block_t list;               /* the ring of free blocks */
    struct {
        uint8_t *base, *end;
    } region[REGIONS];
    unsigned regions;
    vk_heap_facts_t facts;
} h;

static uint32_t size_of(const block_t *b)
{
    return (uint32_t)(b->size & ~(word_t)FLAGS);
}

static block_t *after(const block_t *b)
{
    return (block_t *)((uintptr_t)b + size_of(b));
}

static void make_free(block_t *b, uint32_t size)
{
    b->size = size | BEFORE_TAKEN;      /* two free ones never touch */
    ((word_t *)after(b))[-1] = size;
    b->next = h.list.next;
    b->back = &h.list;
    b->next->back = b;
    h.list.next = b;
    after(b)->size &= ~(word_t)BEFORE_TAKEN;
}

static void unlink_block(block_t *b)
{
    b->next->back = b->back;
    b->back->next = b->next;
}

void vk_heap_init(void)
{
    memset(&h, 0, sizeof h);
    h.list.next = h.list.back = &h.list;
}

bool vk_heap_add(void *base, size_t size)
{
    uintptr_t from = ((uintptr_t)base + WORD - 1) & ~(uintptr_t)(WORD - 1);
    uintptr_t to = (uintptr_t)base + size;
    if (h.regions == REGIONS || size > INT32_MAX || to < from + 2 * LEAST)
        return false;
    uint32_t room = (uint32_t)(to - from - WORD) / WORD * WORD;
    vk_enter();
    h.region[h.regions].base = (uint8_t *)from;
    h.region[h.regions++].end = (uint8_t *)from + room;
    /* A taken block without a body ends the region. */
    ((block_t *)(from + room))->size = TAKEN;
    make_free((block_t *)from, room);
    h.facts.size += room;
    vk_leave();
    return true;
}

static uint32_t needs(size_t size)
{
    uint32_t n = (uint32_t)(size + WORD + WORD - 1) / WORD * WORD;
    return n < LEAST ? LEAST : n;
}

static void count(int32_t bytes, int blocks)
{
    h.facts.used += (uint32_t)bytes;
    h.facts.blocks += (uint32_t)blocks;
    if (h.facts.used > h.facts.peak)
        h.facts.peak = h.facts.used;
}

/* Keep `want` bytes of a taken block and free the rest if that is a block. */
static void trim(block_t *b, uint32_t want)
{
    uint32_t all = size_of(b), rest = all - want;
    if (rest < LEAST)
        return;
    b->size = want | (b->size & FLAGS);
    block_t *tail = after(b), *next = (block_t *)((uintptr_t)tail + rest);
    if (!(next->size & TAKEN)) {
        unlink_block(next);
        rest += size_of(next);
    }
    make_free(tail, rest);
}

void *vk_malloc(size_t size)
{
    void *found = NULL;
    vk_enter();
    block_t *best = NULL;
    uint32_t want = size < INT32_MAX ? needs(size) : UINT32_MAX;
    for (block_t *b = h.list.next; b != &h.list; b = b->next)
        if (size_of(b) >= want && (!best || size_of(b) < size_of(best)))
            best = b;
    if (best) {
        unlink_block(best);
        best->size |= TAKEN;
        after(best)->size |= BEFORE_TAKEN;
        trim(best, want);
        count((int32_t)size_of(best), 1);
        found = (uint8_t *)best + WORD;
    } else {
        ++h.facts.refused;
        if (size > h.facts.most_refused)
            h.facts.most_refused = size > UINT32_MAX ? UINT32_MAX : (uint32_t)size;
    }
    vk_leave();
    return found;
}

void *vk_calloc(size_t n, size_t size)
{
    size_t all;
    if (__builtin_mul_overflow(n, size, &all))
        all = SIZE_MAX;
    void *p = vk_malloc(all);
    if (p)
        memset(p, 0, all);
    return p;
}

/* The block of a pointer that vk_malloc gave, or NULL. */
static block_t *block(void *p)
{
    uint8_t *at = (uint8_t *)p - WORD;
    for (unsigned i = 0; i < h.regions; ++i) {
        if (at < h.region[i].base || at >= h.region[i].end || (uintptr_t)p % WORD)
            continue;
        block_t *b = (block_t *)at;
        /* The next one knows whether this one is taken. */
        if (size_of(b) >= LEAST && size_of(b) <= (size_t)(h.region[i].end - at) &&
            (after(b)->size & BEFORE_TAKEN))
            return b;
    }
    ++h.facts.damaged;
    return NULL;
}

void vk_free(void *p)
{
    if (!p)
        return;
    vk_enter();
    block_t *b = block(p);
    if (b) {
        uint32_t size = size_of(b);
        count(-(int32_t)size, -1);
        block_t *next = after(b);
        if (!(next->size & TAKEN)) {
            unlink_block(next);
            size += size_of(next);
        }
        if (!(b->size & BEFORE_TAKEN)) {
            uint32_t before = (uint32_t)((word_t *)b)[-1];
            b = (block_t *)((uint8_t *)b - before);
            unlink_block(b);
            size += before;
        }
        make_free(b, size);
    }
    vk_leave();
}

void *vk_realloc(void *p, size_t size)
{
    if (!p)
        return vk_malloc(size);
    if (!size) {
        vk_free(p);
        return NULL;
    }
    vk_enter();
    block_t *b = block(p);
    uint32_t old = b ? size_of(b) : 0;
    if (b && size < INT32_MAX && needs(size) <= old) {
        trim(b, needs(size));
        count((int32_t)size_of(b) - (int32_t)old, 0);
        vk_leave();
        return p;
    }
    vk_leave();
    void *q = b ? vk_malloc(size) : NULL;
    if (q) {
        memcpy(q, p, old - WORD);
        vk_free(p);
    }
    return q;
}

uint32_t vk_heap_free(void)
{
    return h.facts.size - h.facts.used;
}

void vk_heap_facts(vk_heap_facts_t *out)
{
    vk_enter();
    *out = h.facts;
    out->largest = 0;
    for (block_t *b = h.list.next; b != &h.list; b = b->next)
        if (size_of(b) > out->largest)
            out->largest = size_of(b);
    vk_leave();
}

bool vk_heap_check(void)
{
    bool good = true;
    uint32_t free_bytes = 0, listed = 0;
    vk_enter();
    for (unsigned i = 0; i < h.regions && good; ++i) {
        word_t before = TAKEN;
        uint8_t *at = h.region[i].base;
        while (at < h.region[i].end) {
            const block_t *b = (const block_t *)at;
            uint32_t size = size_of(b);
            if (size < LEAST || size % WORD || size > (size_t)(h.region[i].end - at) ||
                !(b->size & BEFORE_TAKEN) != !before || (!before && !(b->size & TAKEN))) {
                good = false;
                break;
            }
            if (!(b->size & TAKEN)) {
                good &= ((const word_t *)after(b))[-1] == size;
                free_bytes += size;
            }
            before = b->size & TAKEN;
            at += size;
        }
        good &= at == h.region[i].end;
    }
    for (const block_t *b = h.list.next; good && b != &h.list; b = b->next)
        listed += size_of(b);
    good &= listed == free_bytes && free_bytes == h.facts.size - h.facts.used;
    vk_leave();
    return good;
}
