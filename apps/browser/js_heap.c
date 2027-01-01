/* The memory of the machine: cells, the collector, names, strings and numbers. */
#include "js_scan.h"
#include "js_small.h"
#include "js_vm.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* --- Cells --- */

static bool no_room(js_vm_t *vm, uint32_t bytes)
{
    if (vm->step == STEP_ON || vm->step == STEP_ROOM) {
        vm->step = STEP_ROOM;
        vm->wanted = bytes;
    }
    return false;
}

bool js_room(js_vm_t *vm, uint32_t bytes)
{
#ifdef JS_STRESS
    if (js_stress_room(vm, bytes))
        return no_room(vm, bytes);
#endif
    return bytes <= (size_t)(vm->limit - vm->free) || no_room(vm, bytes);
}

void *js_bytes(js_vm_t *vm, unsigned kind, uint32_t bytes)
{
    uint32_t whole = 4 + ((bytes + 3) & ~3u);
    if (bytes >= 1 << 24) {
        js_dead(vm, "out of memory");
        return NULL;
    }
    if (!js_room(vm, whole))
        return NULL;
    uint32_t *p = (uint32_t *)(void *)vm->free;
    vm->free += whole;
    p[whole / 4 - 1] = 0;
    *p = HEAD(kind, bytes);
    return p;
}

uint32_t *js_cell(js_vm_t *vm, unsigned kind, uint32_t words)
{
    if (words >= 1 << 22) {
        js_dead(vm, "out of memory");
        return NULL;
    }
    if (!js_room(vm, 4 + 4 * words))
        return NULL;
    uint32_t *p = (uint32_t *)(void *)vm->free;
    vm->free += 4 + 4 * words;
    *p = HEAD(kind, words);
    memset(p + 1, 0, 4 * words);
    return p;
}

uint32_t js_cell_bytes(uint32_t head)
{
    unsigned kind = head >> 3 & 31;
    uint32_t size = head >> 8;
    return kind < C_INFO     ? 4 + ((size + 3) & ~3u)
           : kind == C_INFO  ? 4 * INFO_WORDS
           : kind < C_OBJECT ? 4 + 4 * size
                             : 4 + 4 * (size & 0xff);
}

/* --- The collector --- */

/* Cells slide down over the dead ones in two walks, without any memory for it. Each cell that
 * somebody points to becomes the start of a chain through all those places, which end with its own
 * first word: that is odd, and a place is not. When a walk comes to the cell, it knows where it
 * will lie and writes that into the places of the chain (Jonkers, 1979). */

typedef struct {
    val_t *from, *end, *next;
    bool lost; /* There was no room for all. */
} marks_t;

enum { LEAST_MARKS = 64 };

static void mark(js_vm_t *vm, marks_t *s, val_t v)
{
    if (v & 1 || !v)
        return;
    if (v & 2) {
        if ((v & 7) != V_NAME || name_id(v) < NAMES_FIXED)
            return;
        js_names_t *names = (js_names_t *)(void *)cell(vm, vm->root[ROOT_NAMES]);
        js_name_t *name = &names->name[name_id(v) - NAMES_FIXED];
        name->size |= NAME_SEEN;
        if (name->size & NAME_CELL)
            *cell(vm, name->at) |= HEAD_SEEN;
        return;
    }
    uint32_t *p = cell(vm, v);
    if (*p & HEAD_SEEN)
        return;
    *p |= HEAD_SEEN;
    unsigned kind = kind_of(p);
    if (kind < C_INFO && kind != C_CODE && kind != C_NAMES)
        return;
    if (s->next == s->end)
        s->lost = true;
    else
        *s->next++ = v;
}

/* Everything that a cell points to. HEAD_BIT of a C_INFO says that it runs. */
static void mark_inside(js_vm_t *vm, marks_t *s, uint32_t *p, bool drop)
{
    unsigned kind = kind_of(p);
    uint32_t i = 1, words = js_cell_bytes(*p) / 4;
    if (kind == C_CODE) {
        const js_code_t *code = (const js_code_t *)(const void *)p;
        for (uint32_t n = js_code_size(code), size; i <= n; i += size) {
            const uint8_t *op = &code->byte[i - 1];
            size = js_op_sizes[*op];
            if (size & OP_NAMED)
                mark(vm, s, NAME(op[1] | op[2] << 8));
            size &= OP_SIZE;
        }
    } else if (kind == C_NAMES) {
        const js_variable_t *name = (const js_variable_t *)(const void *)(p + 1);
        for (i = 0; i < *p >> 10; i++)
            mark(vm, s, NAME(name[i].name));
    } else if (kind >= C_INFO) {
        if (kind == C_INFO) {
            js_info_t *info = (js_info_t *)(void *)p;
            vm->source[info->at >> 24].used = true;
            mark(vm, s, NAME(info->name));
            if (drop && !(*p & HEAD_BIT) && !(info->more & INFO_KEEPS))
                info->code = info->constants = V_NONE;
            i = INFO_RAW_WORDS;
        }
        for (; i < words; i++)
            mark(vm, s, p[i]);
    }
}

static void mark_all(js_vm_t *vm, bool drop)
{
    /* What waits to be looked into lies in the free memory. When that is too small, the walk over
     * all cells finds what is missing. */
    val_t few[LEAST_MARKS];
    marks_t s = {.from = (val_t *)(void *)vm->free, .end = (val_t *)(void *)vm->limit};
    if (s.end - s.from < LEAST_MARKS) {
        s.from = few;
        s.end = few + LEAST_MARKS;
    }
    s.next = s.from;
    for (unsigned i = 0; i < ROOTS; i++)
        mark(vm, &s, vm->root[i]);
    for (const val_t *v = vm->sp; v < vm->top; v++)
        mark(vm, &s, *v);
    for (;;) {
        while (s.next != s.from)
            mark_inside(vm, &s, cell(vm, *--s.next), drop);
        if (!s.lost)
            break;
        s.lost = false;
        for (char *p = js_first_cell(vm); p < vm->free; p += js_cell_bytes(*(uint32_t *)(void *)p))
            if (*(uint32_t *)(void *)p & HEAD_SEEN) {
                mark_inside(vm, &s, (uint32_t *)(void *)p, drop);
                while (s.next != s.from && !s.lost)
                    mark_inside(vm, &s, cell(vm, *--s.next), drop);
            }
    }
}

static inline uint16_t *nexts(js_names_t *names)
{
    return (uint16_t *)(void *)&names->name[names->room];
}
static inline uint16_t *buckets(js_names_t *names)
{
    return nexts(names) + names->room;
}

/* Forgets the names that nobody uses. */
static void sweep_names(js_vm_t *vm)
{
    js_names_t *names = (js_names_t *)(void *)cell(vm, vm->root[ROOT_NAMES]);
    uint16_t *next = nexts(names), *bucket = buckets(names);
    for (uint32_t i = 0; i < names->buckets; i++) {
        uint16_t *link = &bucket[i];
        for (uint32_t id = *link; id; id = next[id - 1])
            if (names->name[id - 1].size & NAME_SEEN) {
                *link = (uint16_t)id;
                link = &next[id - 1];
            }
        *link = 0;
    }
    for (uint32_t i = 0; i < names->used; i++) {
        js_name_t *name = &names->name[i];
        if ((name->size & (NAME_USED | NAME_SEEN)) == NAME_USED) {
            *name = (js_name_t){.size = names->free << 8};
            names->free = i + 1;
        } else if (!(name->size & NAME_CELL) && name->size & NAME_USED)
            vm->source[name->at >> 24].used = true;
        name->size &= ~(uint32_t)NAME_SEEN;
    }
}

/* A source that nothing points into can go. */
static void sweep_sources(js_vm_t *vm)
{
    for (unsigned i = 1; i < JS_SOURCES; i++) {
        js_source_t *s = &vm->source[i];
        if (!s->used && i != vm->next)
            *s = (js_source_t){0};
        if (s->cell)
            *cell(vm, s->cell) |= HEAD_SEEN;
        s->used = false;
    }
}

static inline void thread(js_vm_t *vm, val_t *place)
{
    if (!is_cell(*place))
        return;
    uint32_t *p = cell(vm, *place);
    *place = *p;
    *p = from_cell(vm, place);
}

/* The places that point to p get its new address, and p its first word back. */
static inline void unthread(js_vm_t *vm, uint32_t *p, val_t new)
{
    uint32_t head = *p;
    while (!(head & 1)) {
        uint32_t *place = cell(vm, head);
        head = *place;
        *place = new;
    }
    *p = head;
}

static void thread_inside(js_vm_t *vm, uint32_t *p, uint32_t head, uint32_t words)
{
    unsigned kind = head >> 3 & 31;
    if (kind == C_TABLE) {
        js_names_t *names = (js_names_t *)(void *)p;
        for (uint32_t i = 0; i < names->used; i++)
            if (names->name[i].size & NAME_CELL)
                thread(vm, &names->name[i].at);
    } else if (kind >= C_INFO)
        for (uint32_t i = kind == C_INFO ? INFO_RAW_WORDS : 1; i < words; i++)
            thread(vm, &p[i]);
}

static void slide(js_vm_t *vm)
{
    char *const from = js_first_cell(vm), *new = from;
    uint32_t bytes;
    for (unsigned i = 0; i < ROOTS; i++)
        thread(vm, &vm->root[i]);
    for (unsigned i = 1; i < JS_SOURCES; i++)
        thread(vm, &vm->source[i].cell);
    for (val_t *v = vm->sp; v < vm->top; v++)
        thread(vm, v);
    for (char *at = from; at < vm->free; at += bytes) {
        uint32_t *p = (uint32_t *)(void *)at;
        if (*p & 1 && !(*p & HEAD_SEEN)) {
            bytes = js_cell_bytes(*p);
            continue;
        }
        unthread(vm, p, from_cell(vm, new));
        uint32_t head = *p;
        bytes = js_cell_bytes(head);
        thread_inside(vm, p, head, bytes / 4);
        new += bytes;
    }
    new = from;
    for (char *at = from; at < vm->free; at += bytes) {
        uint32_t *p = (uint32_t *)(void *)at;
        if (*p & 1 && !(*p & HEAD_SEEN)) {
            bytes = js_cell_bytes(*p);
            continue;
        }
        unthread(vm, p, from_cell(vm, new));
        *p &= ~(uint32_t)HEAD_SEEN;
        bytes = js_cell_bytes(*p);
        if (new != at)
            memmove(new, at, bytes);
        new += bytes;
    }
    vm->free = new;
}

/* HEAD_BIT for the functions that run, or none of them. */
static void mark_running(js_vm_t *vm, bool on)
{
    for (val_t *fp = vm->fp; fp; fp = js_caller(vm, fp)) {
        js_info_t *info = js_frame_info(vm, fp);
        info->head = on ? info->head | HEAD_BIT : info->head & ~(uint32_t)HEAD_BIT;
    }
}

void js_collect(js_vm_t *vm, bool drop)
{
    size_t pc = vm->fp ? (size_t)(vm->pc - vm->code->byte) : 0;
    js_set_limit(vm);
    if (drop)
        mark_running(vm, true);
    mark_all(vm, drop);
    if (drop)
        mark_running(vm, false);
    sweep_names(vm);
    sweep_sources(vm);
    slide(vm);
    for (unsigned i = 1; i < JS_SOURCES; i++)
        if (vm->source[i].cell)
            vm->source[i].src = (const char *)(cell(vm, vm->source[i].cell) + 1);
    if (vm->fp) {
        vm->code = (js_code_t *)(void *)cell(vm, vm->fp[F_CODE]);
        vm->pc = vm->code->byte + pc;
    }
    js_set_limit(vm);
    vm->near_of = vm->length_of = V_NONE;
    vm->collections++;
    uint32_t live =
        (uint32_t)(vm->free - (char *)vm) + (uint32_t)((char *)vm->top - (char *)vm->sp);
    if (live > vm->most)
        vm->most = live;
}

/* The stack of what runs can come so far down. Behind that the cells end. */
void js_set_limit(js_vm_t *vm)
{
    val_t *low = vm->fp ? vm->local - vm->code->stack : vm->top;
    vm->limit = (char *)(low < vm->sp ? low : vm->sp);
    if (vm->limit < vm->free)
        vm->limit = vm->free;
}

static bool right(const js_vm_t *vm, val_t v)
{
    if (!is_cell(v))
        return true;
    const char *p = (const char *)cell(vm, v);
    return p >= js_first_cell(vm) && p < vm->free && (*(const uint32_t *)(const void *)p & 3) == 1;
}

bool js_check(const js_vm_t *vm)
{
    const char *at = js_first_cell(vm);
    for (uint32_t bytes; at < vm->free; at += bytes) {
        const uint32_t *p = (const uint32_t *)(const void *)at;
        unsigned kind = kind_of(p);
        if ((*p & 3) != 1 || kind >= C_KINDS)
            return false;
        bytes = js_cell_bytes(*p);
        if (kind >= C_INFO)
            for (uint32_t i = kind == C_INFO ? INFO_RAW_WORDS : 1; i < bytes / 4; i++)
                if (!right(vm, p[i]))
                    return false;
        if (kind >= C_OBJECT && props_of(p) &&
            (!is_kind(vm, p[O_PROPS], C_PROPS) || props_of(p) > *cell(vm, p[O_PROPS]) >> 9))
            return false;
    }
    for (const val_t *v = vm->sp; v < vm->top; v++)
        if (!right(vm, *v))
            return false;
    return at == vm->free && vm->free <= vm->limit;
}

/* --- Names --- */

/* The texts one behind the other, and where each begins. */
/* clang-format off */
static const char texts[] =
#define A(text) #text
#define W(name, text) text
#define S(name, text) text
#include "js_names.h"
#undef A
#undef W
#undef S
    ;
struct texts {
#define A(text) char A_##text[sizeof #text - 1];
#define W(name, text) char A_##name[sizeof text - 1];
#define S(name, text) W(name, text)
#include "js_names.h"
#undef A
#undef W
#undef S
    char end;
};
static const uint16_t places[] = {
#define A(text) offsetof(struct texts, A_##text),
#define W(name, text) A(name)
#define S(name, text) A(name)
#include "js_names.h"
#undef A
#undef W
#undef S
    offsetof(struct texts, end)
};
static const char letters[] =
    "\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a\x0b\x0c\x0d\x0e\x0f"
    "\x10\x11\x12\x13\x14\x15\x16\x17\x18\x19\x1a\x1b\x1c\x1d\x1e\x1f"
    " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_"
    "`abcdefghijklmnopqrstuvwxyz{|}~\x7f";
/* clang-format on */

static js_text_t fixed_text(uint32_t id)
{
    const uint16_t *at = &places[id - NAME_EMPTY - 1];
    return (js_text_t){texts + at[0], (uint32_t)(at[1] - at[0]), false};
}

static val_t find_fixed(const char *p, uint32_t n)
{
    uint32_t low = NAME_EMPTY + 1, high = NAMES_WORDS;
    while (low < high) {
        uint32_t middle = (low + high) / 2;
        js_text_t t = fixed_text(middle);
        uint32_t size = t.n;
        int order = memcmp(p, t.p, n < size ? n : size);
        if (!order && n == size)
            return NAME(middle);
        if (order < 0 || (!order && n < size))
            high = middle;
        else
            low = middle + 1;
    }
    return V_NONE;
}

static uint32_t hash(const char *p, uint32_t n)
{
    enum { MUCH = 32 };
    uint32_t h = n;
    if (n > MUCH) { /* Of a long text the two ends. */
        for (uint32_t i = 0; i < MUCH / 2; i++)
            h = h * 33 ^ (uint8_t)p[i];
        p += n - MUCH / 2;
        n = MUCH / 2;
    }
    while (n--)
        h = h * 33 ^ (uint8_t)*p++;
    return h ^ h >> 15;
}

static js_text_t text_of(const js_vm_t *vm, const js_name_t *name)
{
    js_text_t t = {.n = name->size >> 8, .wide = name->size & NAME_WIDE};
    t.p = name->size & NAME_CELL ? (const char *)(cell(vm, name->at) + 1)
                                 : vm->source[name->at >> 24].src + (name->at & 0xffffff);
    return t;
}

js_text_t js_name_text(const js_vm_t *vm, uint32_t id)
{
    if (id <= NAME_LAST_LETTER)
        return (js_text_t){&letters[id], 1, false};
    if (id == NAME_EMPTY)
        return (js_text_t){"", 0, false};
    if (id < NAMES_FIXED)
        return fixed_text(id);
    const js_names_t *names = (const js_names_t *)(const void *)cell(vm, vm->root[ROOT_NAMES]);
    return text_of(vm, &names->name[id - NAMES_FIXED]);
}

bool js_is_private(const js_vm_t *vm, val_t key)
{
    uint32_t id = name_id(key);
    if ((key & 7) != V_NAME || id < NAMES_FIXED)
        return (key & ~KEY_FLAGS) == (NAME(A_symbol_fields) | V_SYMBOL);
    const js_names_t *names = (const js_names_t *)(const void *)cell(vm, vm->root[ROOT_NAMES]);
    return names->name[id - NAMES_FIXED].size & NAME_PRIVATE;
}

enum { FIRST_NAMES = 64, MOST_NAMES = 0xffff - NAMES_FIXED };

static uint32_t names_bytes(uint32_t room, uint32_t count)
{
    return (uint32_t)(offsetof(js_names_t, name) - 4 + room * (sizeof(js_name_t) + 2) + count * 2);
}

static bool more_names(js_vm_t *vm)
{
    js_names_t *old =
        vm->root[ROOT_NAMES] ? (js_names_t *)(void *)cell(vm, vm->root[ROOT_NAMES]) : NULL;
    uint32_t room = old ? old->room + old->room / 2 : FIRST_NAMES, count = 64;
    if (old && old->room == MOST_NAMES)
        return js_dead(vm, "out of memory");
    if (room > MOST_NAMES)
        room = MOST_NAMES;
    while (count * 2 <= room)
        count *= 2;
    js_names_t *names = js_bytes(vm, C_TABLE, names_bytes(room, count));
    if (!names)
        return false;
    memset((char *)names + 4, 0, names_bytes(room, count));
    names->room = room;
    names->buckets = count;
    if (old) {
        names->used = old->used;
        names->free = old->free;
        memcpy(names->name, old->name, old->used * sizeof *old->name);
    }
    vm->root[ROOT_NAMES] = from_cell(vm, names);
    for (uint32_t i = 0; i < names->used; i++) {
        const js_name_t *name = &names->name[i];
        if (!(name->size & NAME_USED) || name->size & NAME_IS_SYMBOL)
            continue;
        js_text_t t = text_of(vm, name);
        uint16_t *bucket = &buckets(names)[hash(t.p, t.n) & (count - 1)];
        nexts(names)[i] = *bucket;
        *bucket = (uint16_t)(i + 1);
    }
    return true;
}

bool js_names_start(js_vm_t *vm)
{
    return more_names(vm);
}

static bool is_wide(const char *p, uint32_t n)
{
    while (n--)
        if ((signed char)*p++ < 0)
            return true;
    return false;
}

/* A new name, which the table has room for. */
static uint32_t new_name(js_names_t *names, uint32_t at, uint32_t size)
{
    uint32_t i = names->free;
    if (i)
        names->free = names->name[--i].size >> 8;
    else
        i = names->used++;
    names->name[i] = (js_name_t){at, size};
    return i;
}

bool js_names_room(js_vm_t *vm)
{
    const js_names_t *names = (const js_names_t *)(const void *)cell(vm, vm->root[ROOT_NAMES]);
    return names->used < names->room || names->free || more_names(vm);
}

val_t js_intern(js_vm_t *vm, const char *p, uint32_t n, uint32_t at, unsigned flags)
{
    if (!(flags & (NAME_PRIVATE | NAME_SHARED))) {
        if (n <= 1 && (!n || (signed char)*p >= 0))
            return NAME(n ? (uint8_t)*p : NAME_EMPTY);
        val_t v = find_fixed(p, n);
        if (v)
            return v;
    }
    js_names_t *names = (js_names_t *)(void *)cell(vm, vm->root[ROOT_NAMES]);
    uint32_t h = hash(p, n);
    for (uint32_t id = buckets(names)[h & (names->buckets - 1)]; id; id = nexts(names)[id - 1]) {
        const js_name_t *name = &names->name[id - 1];
        if (name->size >> 8 == n && !((name->size ^ flags) & (NAME_PRIVATE | NAME_SHARED))) {
            js_text_t t = text_of(vm, name);
            if (t.p == p || !memcmp(t.p, p, n))
                return NAME(id - 1 + NAMES_FIXED);
        }
    }
    if (!js_names_room(vm))
        return V_NONE;
    names = (js_names_t *)(void *)cell(vm, vm->root[ROOT_NAMES]);
    if (at == ~0u) {
        char *copy = js_bytes(vm, C_STRING, n);
        if (!copy)
            return V_NONE;
        memcpy(copy + 4, p, n);
        at = from_cell(vm, copy);
        flags |= NAME_CELL;
    }
    if (is_wide(p, n)) {
        flags |= NAME_WIDE;
        if (flags & NAME_CELL)
            *cell(vm, at) |= HEAD_BIT;
    }
    uint32_t i = new_name(names, at, n << 8 | flags | NAME_USED);
    uint16_t *bucket = &buckets(names)[h & (names->buckets - 1)];
    nexts(names)[i] = *bucket;
    *bucket = (uint16_t)(i + 1);
    return NAME(i + NAMES_FIXED);
}

val_t js_symbol(js_vm_t *vm, val_t description)
{
    if (!js_names_room(vm))
        return V_NONE;
    js_names_t *names = (js_names_t *)(void *)cell(vm, vm->root[ROOT_NAMES]);
    js_text_t t = js_text(vm, description);
    char *copy = js_bytes(vm, C_STRING, t.n);
    if (!copy)
        return V_NONE;
    memcpy(copy + 4, t.p, t.n);
    uint32_t flags = NAME_USED | NAME_IS_SYMBOL | NAME_CELL | (t.wide ? NAME_WIDE : 0);
    return NAME(new_name(names, from_cell(vm, copy), t.n << 8 | flags) + NAMES_FIXED) | V_SYMBOL;
}

/* --- Strings --- */

/* UTF-8, in which half of a pair of UTF-16 may stand alone as three bytes. The two halves of a pair
 * never stand behind each other. Most strings are ASCII, and say so. */

js_text_t js_text(const js_vm_t *vm, val_t v)
{
    if (is_name(v))
        return js_name_text(vm, name_id(v));
    const uint32_t *p = cell(vm, v);
    if (kind_of(p) == C_ROPE) {
        if (p[ROPE_RIGHT])
            return (js_text_t){NULL, (uint32_t)to_int(p[ROPE_SIZE]), *p & HEAD_BIT};
        v = p[ROPE_LEFT];
        if (is_name(v))
            return js_name_text(vm, name_id(v));
        p = cell(vm, v);
    }
    return (js_text_t){(const char *)(p + 1), *p >> 8, *p & HEAD_BIT};
}

val_t js_string(js_vm_t *vm, const char *p, uint32_t n)
{
    if (n <= 1 && (!n || (signed char)*p >= 0))
        return NAME(n ? (uint8_t)*p : NAME_EMPTY);
    uint32_t *copy = js_bytes(vm, C_STRING, n);
    if (!copy)
        return V_NONE;
    memcpy(copy + 1, p, n);
    if (is_wide(p, n))
        *copy |= HEAD_BIT;
    return from_cell(vm, copy);
}

/* The last cell becomes a string of the `n` bytes at p, which lie in it. */
val_t js_cut(js_vm_t *vm, uint32_t *last, const char *p, uint32_t n)
{
    vm->free = (char *)last;
    if (n <= 1 && (!n || (signed char)*p >= 0))
        return js_string(vm, p, n);
    char *to = (char *)(last + 1);
    memmove(to, p, n);
    *last = HEAD(C_STRING, n) | (is_wide(to, n) ? HEAD_BIT : 0);
    for (vm->free = to + n; (uintptr_t)vm->free & 3; vm->free++)
        *vm->free = 0;
    return from_cell(vm, last);
}

/* Whether a text that ends before `high + 3` and one that begins at `low` meet in a pair. */
static bool halves(const char *high, const char *low)
{
    return high[0] == '\xed' && (high[1] & 0xf0) == 0xa0 && low[0] == '\xed' &&
           (low[1] & 0xf0) == 0xb0;
}

uint32_t js_join_halves(char *out, uint32_t n, uint32_t more)
{
    const char *high = out + n - 3, *low = out + n;
    if (n < 3 || more != 3 || !halves(high, low))
        return n + more;
    uint32_t code = 0x10000 + ((js_letter_at(&high) & 0x3ff) << 10);
    code += js_letter_at(&low) & 0x3ff;
    return n - 3 + js_utf8(code, out + n - 3);
}

static bool is_rope(const js_vm_t *vm, val_t v)
{
    return is_kind(vm, v, C_ROPE) && cell(vm, v)[ROPE_RIGHT];
}

bool js_flat(js_vm_t *vm, val_t *at)
{
    if (!is_rope(vm, *at)) {
        if (is_kind(vm, *at, C_ROPE))
            *at = cell(vm, *at)[ROPE_LEFT];
        return true;
    }
    uint32_t *rope = cell(vm, *at), n = (uint32_t)to_int(rope[ROPE_SIZE]);
    /* The left sides that wait, in free memory behind the new string. */
    uint32_t *flat = js_bytes(vm, C_STRING, n);
    if (!flat)
        return false;
    val_t *wait = (val_t *)(void *)vm->free, *last = (val_t *)(void *)vm->limit, v = *at;
    val_t *next = wait;
    char *p = (char *)(flat + 1) + n;
    for (;;) {
        while (is_rope(vm, v)) {
            if (next == last) {
                vm->free = (char *)flat;
                return no_room(vm, n + 4 + 8 * (uint32_t)(next - wait) + 1024);
            }
            *next++ = cell(vm, v)[ROPE_LEFT];
            v = cell(vm, v)[ROPE_RIGHT];
        }
        js_text_t t = js_text(vm, v);
        p -= t.n;
        memcpy(p, t.p, t.n);
        if (next == wait)
            break;
        v = *--next;
    }
    *flat |= *rope & HEAD_BIT;
    vm->charge += (int32_t)(n / 64);
    *at = rope[ROPE_LEFT] = from_cell(vm, flat);
    rope[ROPE_RIGHT] = V_NONE;
    return true;
}

val_t js_concat(js_vm_t *vm, val_t a, val_t b)
{
    enum { SHORT = 40 };
    js_text_t x = js_text(vm, a), y = js_text(vm, b);
    if (!x.n)
        return b;
    if (!y.n)
        return a;
    bool pair = x.wide && y.wide && (!x.p || !y.p || (x.n >= 3 && halves(x.p + x.n - 3, y.p)));
    uint32_t n = x.n + y.n;
    if (pair || (n <= SHORT && x.p && y.p)) {
        /* In one piece. Where the halves of a pair could meet only that shows it. */
        if (!x.p || !y.p) {
            if (!js_flat(vm, &a) || !js_flat(vm, &b))
                return V_NONE;
            return js_concat(vm, a, b);
        }
        uint32_t *flat = js_bytes(vm, C_STRING, n);
        if (!flat)
            return V_NONE;
        char *out = (char *)(flat + 1);
        memcpy(out, x.p, x.n);
        memcpy(out + x.n, y.p, y.n);
        if (pair) {
            memmove(out + js_join_halves(out, x.n, 3), y.p + 3, y.n - 3);
            return js_cut(vm, flat, out, n - 2);
        }
        if (x.wide || y.wide)
            *flat |= HEAD_BIT;
        return from_cell(vm, flat);
    }
    if (n > vm->size) {
        js_dead(vm, "out of memory");
        return V_NONE;
    }
    uint32_t *rope = js_cell(vm, C_ROPE, ROPE_WORDS - 1);
    if (!rope)
        return V_NONE;
    rope[ROPE_LEFT] = a;
    rope[ROPE_RIGHT] = b;
    rope[ROPE_SIZE] = from_int((int32_t)n);
    if (x.wide || y.wide)
        *rope |= HEAD_BIT;
    return from_cell(vm, rope);
}

uint32_t js_utf8(uint32_t code, char *out)
{
    if (code < 0x80) {
        out[0] = (char)code;
        return 1;
    }
    if (code < 0x800) {
        out[0] = (char)(0xc0 | code >> 6);
        out[1] = (char)(0x80 | (code & 63));
        return 2;
    }
    if (code < 0x10000) {
        out[0] = (char)(0xe0 | code >> 12);
        out[1] = (char)(0x80 | (code >> 6 & 63));
        out[2] = (char)(0x80 | (code & 63));
        return 3;
    }
    out[0] = (char)(0xf0 | code >> 18);
    out[1] = (char)(0x80 | (code >> 12 & 63));
    out[2] = (char)(0x80 | (code >> 6 & 63));
    out[3] = (char)(0x80 | (code & 63));
    return 4;
}

/* Bytes of the letter that begins with c. A page can have any bytes: a stray one counts alone. */
static uint32_t letter_bytes(uint8_t c)
{
    return c < 0xc0 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
}

uint32_t js_letter_at(const char **p)
{
    const uint8_t *c = (const uint8_t *)*p;
    uint32_t n = letter_bytes(*c);
    *p += n;
    switch (n) {
    case 1:
        return *c;
    case 2:
        return (c[0] & 31u) << 6 | (c[1] & 63u);
    case 3:
        return (c[0] & 15u) << 12 | (c[1] & 63u) << 6 | (c[2] & 63u);
    default:
        return (c[0] & 7u) << 18 | (c[1] & 63u) << 12 | (c[2] & 63u) << 6 | (c[3] & 63u);
    }
}

/* A letter as a small or a capital one: what Latin, Greek and Cyrillic have, where both take the
 * same number of bytes. */
uint32_t js_case(uint32_t c, bool up)
{
    enum { PAIRS = 1 }; /* A capital letter, and behind it the small one. */
    static const struct {
        uint16_t first, last, to;
    } capitals[] = {{'A', 'Z', 32},          {0xc0, 0xd6, 32},       {0xd8, 0xde, 32},
                    {0x100, 0x12f, PAIRS},   {0x132, 0x137, PAIRS},  {0x139, 0x148, PAIRS},
                    {0x14a, 0x177, PAIRS},   {0x179, 0x17e, PAIRS},  {0x386, 0x386, 38},
                    {0x388, 0x38a, 37},      {0x38c, 0x38c, 64},     {0x38e, 0x38f, 63},
                    {0x391, 0x3ab, 32},      {0x400, 0x40f, 80},     {0x410, 0x42f, 32},
                    {0x460, 0x481, PAIRS},   {0x48a, 0x4bf, PAIRS},  {0x4d0, 0x52f, PAIRS},
                    {0x1e00, 0x1e95, PAIRS}, {0x1ea0, 0x1eff, PAIRS}};
    for (unsigned i = 0; i < sizeof capitals / sizeof *capitals; i++) {
        uint32_t first = capitals[i].first, to = capitals[i].to, n = capitals[i].last - first;
        if (to == PAIRS) {
            if (c - first <= n)
                return first + ((c - first) | 1) - up;
        } else if (c - first - (up ? to : 0) <= n)
            return up ? c - to : c + to;
    }
    return c;
}

/* The byte where the unit `at` is, or where a pair begins whose second half it is, with *half. */
static uint32_t byte_at(js_vm_t *vm, val_t v, const js_text_t *t, uint32_t at, bool *half)
{
    uint32_t unit = 0, byte = 0;
    *half = false;
    if (!t->wide)
        return at;
    if (v == vm->near_of && vm->near_unit <= at) {
        unit = vm->near_unit;
        byte = vm->near_byte;
    }
    while (byte < t->n) {
        uint32_t n = letter_bytes((uint8_t)t->p[byte]), units = n == 4 ? 2 : 1;
        if (unit + units > at) {
            *half = unit != at;
            break;
        }
        unit += units;
        byte += n;
    }
    byte = byte < t->n ? byte : t->n; /* The last letter may be cut. */
    vm->near_of = v;
    vm->near_unit = unit;
    vm->near_byte = byte;
    return byte;
}

uint32_t js_byte_of(js_vm_t *vm, val_t v, uint32_t unit)
{
    js_text_t t = js_text(vm, v);
    bool half;
    uint32_t byte = byte_at(vm, v, &t, unit, &half) + (half ? 4 : 0);
    return byte < t.n ? byte : t.n;
}

uint32_t js_units(js_vm_t *vm, val_t v, uint32_t to)
{
    js_text_t t = js_text(vm, v);
    if (!t.wide)
        return to;
    uint32_t unit = 0, byte = 0;
    if (v == vm->near_of && vm->near_byte <= to) {
        unit = vm->near_unit;
        byte = vm->near_byte;
    }
    while (byte < to) {
        uint32_t n = letter_bytes((uint8_t)t.p[byte]);
        unit += n == 4 ? 2 : 1;
        byte += n;
    }
    return unit;
}

uint32_t js_length(js_vm_t *vm, val_t v)
{
    js_text_t t = js_text(vm, v);
    if (!t.wide)
        return t.n;
    /* A loop over a string asks for this in every turn. */
    if (vm->length_of != v || !v) {
        vm->length = js_units(vm, v, t.n);
        vm->length_of = v;
    }
    return vm->length;
}

int js_unit(js_vm_t *vm, val_t v, uint32_t at)
{
    js_text_t t = js_text(vm, v);
    bool half;
    if (!t.wide)
        return at < t.n ? (uint8_t)t.p[at] : -1;
    uint32_t byte = byte_at(vm, v, &t, at, &half);
    if (byte >= t.n)
        return -1;
    const char *p = t.p + byte;
    uint32_t code = js_letter_at(&p);
    if (code < 0x10000)
        return (int)code;
    code -= 0x10000;
    return (int)(half ? 0xdc00 + (code & 0x3ff) : 0xd800 + (code >> 10));
}

val_t js_slice(js_vm_t *vm, val_t v, uint32_t from, uint32_t to)
{
    js_text_t t = js_text(vm, v);
    if (from >= to)
        return NAME(NAME_EMPTY);
    if (!t.wide)
        return !from && to >= t.n ? v : js_string(vm, t.p + from, (to < t.n ? to : t.n) - from);
    bool half, half_end;
    char ends[2][3];
    uint32_t first = byte_at(vm, v, &t, from, &half), n[2] = {0};
    if (half) { /* The second half of a pair, by itself. */
        n[0] = js_utf8((uint32_t)js_unit(vm, v, from), ends[0]);
        first = first + 4 < t.n ? first + 4 : t.n;
    }
    uint32_t last = byte_at(vm, v, &t, to, &half_end);
    if (half_end) {
        n[1] = js_utf8((uint32_t)js_unit(vm, v, to - 1), ends[1]);
        if (half && last < first) /* Nothing but the end of the same pair. */
            n[1] = 0;
    }
    if (last < first)
        last = first;
    uint32_t bytes = last - first + n[0] + n[1];
    if (!n[0] && !n[1])
        return js_string(vm, t.p + first, bytes);
    uint32_t *copy = js_bytes(vm, C_STRING, bytes);
    if (!copy)
        return V_NONE;
    *copy |= HEAD_BIT;
    char *out = (char *)(copy + 1);
    memcpy(out, ends[0], n[0]);
    memcpy(out + n[0], t.p + first, last - first);
    memcpy(out + n[0] + last - first, ends[1], n[1]);
    return from_cell(vm, copy);
}

/* By UTF-16, in which pairs stand before what begins with 0xee. */
int js_compare(const js_text_t *a, const js_text_t *b)
{
    uint32_t n = a->n < b->n ? a->n : b->n, i = 0;
    int order = memcmp(a->p, b->p, n);
    if (!order)
        return a->n < b->n ? -1 : a->n > b->n;
    if (a->wide && b->wide) {
        while (a->p[i] == b->p[i])
            i++;
        uint8_t x = (uint8_t)a->p[i], y = (uint8_t)b->p[i];
        if ((x >= 0xf0) != (y >= 0xf0) && x >= 0xee && y >= 0xee)
            return x >= 0xf0 ? -1 : 1;
    }
    return order;
}

bool js_same_text(const js_vm_t *vm, val_t a, val_t b)
{
    if (a == b)
        return true;
    if (is_name(a) && is_name(b))
        return false;
    js_text_t x = js_text(vm, a), y = js_text(vm, b);
    return x.n == y.n && !memcmp(x.p, y.p, x.n);
}

/* --- Numbers --- */

enum { INT_MOST = (1 << 30) - 1 };

val_t js_number(js_vm_t *vm, double x)
{
    /* The chip has no doubles, so whether this is a whole number is told from its bits. */
    uint64_t bits;
    memcpy(&bits, &x, sizeof x);
    uint32_t high = (uint32_t)(bits >> 32), low = (uint32_t)bits;
    int power = (int)(high >> 20 & 0x7ff) - 1023;
    if (!bits)
        return from_int(0);
    if (power >= 0 && power < 30) {
        uint32_t top = (high & 0xfffff) | 1 << 20, n, rest;
        if (power <= 20) {
            n = top >> (20 - power);
            rest = (top & ((1u << (20 - power)) - 1)) | low;
        } else {
            n = top << (power - 20) | low >> (52 - power);
            rest = low << (power - 20);
        }
        if (!rest)
            return from_int(high >> 31 ? -(int32_t)n : (int32_t)n);
    }
    if (x == -INT_MOST - 1)
        return from_int(-INT_MOST - 1);
    uint32_t *p = js_bytes(vm, C_NUMBER, sizeof x);
    if (!p)
        return V_NONE;
    memcpy(p + 1, &x, sizeof x);
    return from_cell(vm, p);
}

double js_double(const js_vm_t *vm, val_t v)
{
    double x;
    if (is_int(v))
        return to_int(v);
    memcpy(&x, cell(vm, v) + 1, sizeof x);
    return x;
}

static uint32_t print_int(uint32_t n, char *out)
{
    char back[12];
    uint32_t i = 0, size = 0;
    do
        back[i++] = (char)('0' + n % 10);
    while (n /= 10);
    while (i)
        out[size++] = back[--i];
    return size;
}

uint32_t js_print_number(double x, char *out)
{
    char text[32], *p = out;
    if (isnan(x)) {
        memcpy(out, "NaN", 3);
        return 3;
    }
    if (x < 0) {
        *p++ = '-';
        x = -x;
    }
    if (isinf(x)) {
        memcpy(p, "Infinity", 8);
        return (uint32_t)(p - out) + 8;
    }
    if (x < 4294967296.0 && x == (uint32_t)x)
        return (uint32_t)(p - out) + print_int((uint32_t)x, p);
    /* As few digits as read back as the same number. 15 always hold what they say, except for
     * numbers so small that they have fewer bits. */
    for (int n = x < 1e-307 ? 1 : 15; n <= 17; n++) {
        snprintf(text, sizeof text, "%.*e", n - 1, x);
        if (strtod(text, NULL) == x)
            break;
    }
    char *e = strchr(text, 'e'), digits[20];
    int point = atoi(e + 1) + 1, n = 0;
    for (const char *from = text; from < e; from++)
        if (*from != '.')
            digits[n++] = *from;
    while (n > 1 && digits[n - 1] == '0')
        n--;
    if (point > 21 || point < -5) {
        *p++ = digits[0];
        if (n > 1) {
            *p++ = '.';
            memcpy(p, digits + 1, (size_t)n - 1);
            p += n - 1;
        }
        *p++ = 'e';
        *p++ = point > 0 ? '+' : '-';
        p += print_int((uint32_t)(point > 0 ? point - 1 : 1 - point), p);
    } else if (point <= 0) {
        *p++ = '0';
        *p++ = '.';
        for (int i = point; i < 0; i++)
            *p++ = '0';
        memcpy(p, digits, (size_t)n);
        p += n;
    } else
        for (int i = 0; i < (n > point ? n : point); i++) {
            if (i == point)
                *p++ = '.';
            *p++ = i < n ? digits[i] : '0';
        }
    return (uint32_t)(p - out);
}

static int digit_of(char c)
{
    return c >= '0' && c <= '9'                 ? c - '0'
           : (c | 32) >= 'a' && (c | 32) <= 'z' ? (c | 32) - 'a' + 10
                                                : 99;
}

/* Digits with a point and an exponent from p on. Behind them, or NULL when there are none. */
const char *js_read_digits(const char *p, const char *end, double *x)
{
    enum { MOST = 40 }; /* More digits than that change nothing that shows. */
    char text[MOST + 16];
    int n = 0, power = 0;
    bool any = false, point = false;
    for (; p < end; p++) {
        if (*p == '.' && !point)
            point = true;
        else if (*p >= '0' && *p <= '9') {
            any = true;
            if (n < MOST && (n || *p != '0'))
                text[n++] = *p;
            else if (n)
                power++;
            power -= point;
        } else if (*p != '_')
            break;
    }
    if (!any)
        return NULL;
    if (p < end && (*p | 32) == 'e') {
        const char *q = p + 1;
        bool minus = q < end && *q == '-';
        q += q < end && (*q == '-' || *q == '+');
        int e = 0;
        if (q < end && *q >= '0' && *q <= '9') {
            for (; q < end && ((*q >= '0' && *q <= '9') || *q == '_'); q++)
                if (*q != '_' && e < 100000)
                    e = e * 10 + *q - '0';
            power += minus ? -e : e;
            p = q;
        }
    }
    *x = 0;
    if (n) {
        if (n <= 9 && !power) {
            for (int i = 0; i < n; i++)
                *x = *x * 10 + text[i] - '0';
        } else {
            snprintf(text + n, sizeof text - (size_t)n, "e%d", power);
            *x = strtod(text, NULL);
        }
    }
    return p;
}

/* A number with a base, as in 0xff. */
const char *js_read_base(const char *p, const char *end, int base, double *x)
{
    for (*x = 0; p < end && (digit_of(*p) < base || *p == '_'); p++)
        if (*p != '_')
            *x = *x * base + digit_of(*p);
    return p;
}

double js_read_number(js_text_t t)
{
    const char *p = t.p, *end = p + t.n;
    double x = 0;
    p = js_skip_space(p, end);
    while (end > p && js_space_before(p, end) != end)
        end = js_space_before(p, end);
    if (p == end)
        return 0;
    int mark = end - p > 2 && *p == '0' ? p[1] | 32 : 0;
    if (mark == 'x' || mark == 'o' || mark == 'b') {
        p = js_read_base(p + 2, end, mark == 'x' ? 16 : mark == 'o' ? 8 : 2, &x);
        return p == end && !memchr(t.p, '_', t.n) ? x : NAN;
    }
    bool minus = *p == '-';
    p += *p == '-' || *p == '+';
    if (end - p == 8 && !memcmp(p, "Infinity", 8))
        return minus ? -INFINITY : INFINITY;
    p = js_read_digits(p, end, &x);
    if (p != end || memchr(t.p, '_', t.n))
        return NAN;
    return minus ? -x : x;
}

/* Behind the space from p on. */
const char *js_skip_space(const char *p, const char *end)
{
    for (int n; p < end; p += n) {
        n = *p == ' ' || (*p >= '\t' && *p <= '\r') ? 1
            : (signed char)*p < 0                   ? js_wide_space(p)
                                                    : 0;
        if (!n)
            break;
    }
    return p;
}

/* Before one space that ends at `end`, or `end`. */
const char *js_space_before(const char *p, const char *end)
{
    if (end[-1] == ' ' || (end[-1] >= '\t' && end[-1] <= '\r'))
        return end - 1;
    for (int n = 2; n < 4; n++)
        if ((signed char)end[-1] < 0 && end - p >= n && js_wide_space(end - n) == n)
            return end - n;
    return end;
}
