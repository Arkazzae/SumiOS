/* ARM7TDMI interpreter, based on the SolOS ARM and Thumb decoders.
 * pc is the next fetch, r15 the pipelined PC seen by the instruction. */
#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("Os")
#endif
#include "internal.h"
/* The four flags are kept apart while instructions run: neg has N in its top bit,
 * zero is 0 when Z is set, carry is 0 or 1 and over has V in its top bit. Packing
 * them into psr costs more than most instructions do. */
static inline uint32_t packed(const gba_cpu_t *c)
{
    return (c->psr & 0x0fffffff) | (c->neg & NEG) | (c->zero ? 0 : ZERO) | c->carry << 29 |
           (c->over & NEG) >> 3;
}
static inline void unpack(gba_cpu_t *c, uint32_t psr)
{
    c->neg = psr;
    c->zero = ~psr & ZERO;
    c->carry = (psr >> 29) & 1;
    c->over = psr << 3;
}
static unsigned bank(unsigned psr)
{
    switch (psr & 31) {
    case 17:
        return 1;
    case 18:
        return 2;
    case 19:
        return 3;
    case 23:
        return 4;
    case 27:
        return 5;
    default:
        return 0;
    }
}
static void status(gba_t *g, uint32_t psr)
{
    gba_cpu_t *c = &g->cpu;
    unsigned a = bank(c->psr), b = bank(psr);
    gba_drop(g);
    if (a != b) {
        if (a == 1 || b == 1)
            for (unsigned j = 0; j < 5; j++) {
                uint32_t v = c->r[8 + j];
                c->r[8 + j] = c->fiq[j];
                c->fiq[j] = v;
            }
        for (unsigned i = 0; i < 2; i++) {
            c->bank[a][i] = c->r[13 + i];
            c->r[13 + i] = c->bank[b][i];
        }
    }
    c->psr = psr;
    unpack(c, psr);
    g->limit = 0; /* An interrupt may be allowed now. */
}
static void restore(gba_t *g)
{
    unsigned b = bank(g->cpu.psr);
    if (b)
        status(g, g->cpu.spsr[b]);
}
static bool cond(const gba_cpu_t *c, unsigned n)
{
    bool pass = true, ge = (int32_t)(c->neg ^ c->over) >= 0;
    switch (n >> 1) {
    case 0:
        pass = !c->zero;
        break;
    case 1:
        pass = c->carry;
        break;
    case 2:
        pass = c->neg >> 31;
        break;
    case 3:
        pass = c->over >> 31;
        break;
    case 4:
        pass = c->carry && c->zero;
        break;
    case 5:
        pass = ge;
        break;
    case 6:
        pass = c->zero && ge;
        break;
    }
    return pass ^ (n & 1);
}
static inline void nz(gba_cpu_t *c, uint32_t v)
{
    c->neg = c->zero = v;
}
static inline uint32_t plus(gba_cpu_t *c, uint32_t a, uint32_t b)
{
    uint32_t v = a + b;
    c->carry = v < a;
    c->over = ~(a ^ b) & (a ^ v);
    nz(c, v);
    return v;
}
static inline uint32_t minus(gba_cpu_t *c, uint32_t a, uint32_t b)
{
    uint32_t v = a - b;
    c->carry = a >= b;
    c->over = (a ^ b) & (a ^ v);
    nz(c, v);
    return v;
}
/* A Thumb immediate has no sign bit. Only a change of sign from positive to
 * negative on addition, or the reverse on subtraction, can set V. */
static inline uint32_t plus_small(gba_cpu_t *c, uint32_t a, unsigned b)
{
    uint32_t v = a + b;
    c->carry = v < a;
    c->over = ~a & v;
    nz(c, v);
    return v;
}
static inline uint32_t minus_small(gba_cpu_t *c, uint32_t a, unsigned b)
{
    uint32_t v = a - b;
    c->carry = a >= b;
    c->over = a & ~v;
    nz(c, v);
    return v;
}
void gba_added(gba_cpu_t *c, uint32_t a, uint32_t b)
{
    plus(c, a, b);
}
void gba_taken(gba_cpu_t *c, uint32_t a, uint32_t b)
{
    minus(c, a, b);
}
static uint32_t with_carry(gba_cpu_t *c, uint32_t a, uint32_t b, bool set)
{
    unsigned in = c->carry;
    uint32_t v = a + b + in;
    if (set) {
        c->carry = v < a || (in && v == a);
        c->over = ~(a ^ b) & (a ^ v);
        nz(c, v);
    }
    return v;
}
/* Shift by a register or by the number in the instruction, where 0 means 32 or,
 * for a rotation, one bit through the carry. Both results come back in registers:
 * a pointer to the carry would keep it in memory all through the inner loops. */
typedef struct {
    uint32_t v, carry;
} shifted_t;
static __attribute__((noinline)) shifted_t shift(uint32_t v, unsigned kind, unsigned n,
                                                 bool immediate, uint32_t carry)
{
    if (!n) {
        if (!immediate || !kind)
            return (shifted_t){v, carry};
        if (kind == 3)
            return (shifted_t){v >> 1 | carry << 31, v & 1};
        n = 32;
    }
    if (kind == 3) {
        v = rotate(v, n);
        return (shifted_t){v, v >> 31};
    }
    if (n < 32) {
        carry = (kind ? v >> (n - 1) : v >> (32 - n)) & 1;
        return (shifted_t){!kind       ? v << n
                           : kind == 1 ? v >> n
                                       : (uint32_t)((int32_t)v >> n),
                           carry};
    }
    if (kind == 2)
        return (shifted_t){(uint32_t)((int32_t)v >> 31), v >> 31};
    return (shifted_t){0, n > 32 ? 0 : kind ? v >> 31 : v & 1};
}
/* The general way for LDM and STM: any region, banked registers, an empty list. */
static void multiple(gba_t *g, uint32_t base, unsigned rn, unsigned list, bool load, bool up,
                     bool pre, bool write, bool user)
{
    gba_cpu_t *c = &g->cpu;
    unsigned count = 0;
    for (unsigned bits = list; bits; bits &= bits - 1)
        count += 4;
    if (!list) {
        list = 1 << 15;
        count = 64;
    }
    uint32_t end = up ? base + count : base - count;
    uint32_t a = (up ? base : end) + (pre == up ? 4 : 0);
    unsigned before = packed(c);
    bool exception = load && (list & 0x8000);
    if (load)
        g->penalty++;
    if (user && !exception)
        status(g, (before & ~31u) | 31);
    bool first = true;
    for (unsigned i = 0; list; i++, list >>= 1) {
        if (!(list & 1))
            continue;
        if (load) {
            uint32_t v = gba_read(g, a, 4);
            if (!first)
                g->penalty += cost(g, a, 4, true) - cost(g, a, 4, false);
            if (i == 15) {
                if (user)
                    restore(g);
                jump(c, v);
            } else
                c->r[i] = v;
        } else {
            uint32_t v = write && i == rn && !first ? end : c->r[i];
            if (i == 15)
                v += (c->psr & THUMB) ? 2 : 4;
            gba_write(g, a, v, 4);
        }
        first = false;
        a += 4;
    }
    if (user && !exception)
        status(g, before);
    if (write)
        c->r[rn] = end;
}

/* Code runs from a window: a page of the cartridge in the pool, or IWRAM. ip
 * points at the next instruction there, so a fetch is one load, and pc is worked
 * out only when somebody asks. A window is set at a jump that leaves the one
 * before, at its end and after every event. */
_Static_assert(offsetof(gba_t, iwram) % 4 == 0 && offsetof(gba_t, vram) % 4 == 0 &&
                   offsetof(gba_t, palette) % 4 == 0 && offsetof(gba_t, oam) % 4 == 0 &&
                   offsetof(gba_t, io) % 4 == 0 && sizeof(gba_t) % 4 == 0,
               "aligned memory");
#define ALWAYS      inline __attribute__((always_inline))
enum { IWRAM_WINDOW = 32768 - 8 };
static inline uint32_t address(const gba_t *g, const uint8_t *ip)
{
    return (uint32_t)(uintptr_t)ip + g->code_offset;
}
static inline uint32_t fetch(const uint8_t *p, bool small)
{
    return small ? *(const half_t *)p : *(const word_t *)p;
}
/* The processor has fetched two instructions ahead. A program in RAM can overwrite
 * them and still runs the old ones. Keep those when a store or an event may do it. */
static void keep(gba_t *g, const uint8_t *ip)
{
    gba_cpu_t *c = &g->cpu;
    bool small = c->psr & THUMB;
    if (g->code != g->iwram)
        return;
    c->pipe[0] = fetch(ip, small);
    c->pipe[1] = fetch(ip + (small ? 2 : 4), small);
    c->pipe_pc = address(g, ip);
}
static bool window(gba_t *g, const uint8_t *base, uint32_t start, unsigned size)
{
    g->code = base;
    g->code_pc = start;
    g->code_size = size;
    g->end = base + size;
    g->ip = base + (g->cpu.pc - start);
    g->code_offset = start - (uint32_t)(uintptr_t)base;
    return true;
}
static bool enter(gba_t *g)
{
    gba_cpu_t *c = &g->cpu;
    uint32_t a = c->pc;
    bool small = c->psr & THUMB;
    unsigned region = a >> 24, size = small ? 2 : 4;
    const uint8_t *first = g->wait[0][!small], *next = g->wait[1][!small];
    g->fetch[0] = next[region & 15];
    g->fetch[1] = first[region & 15];
    g->jump = g->fetch[0] + g->fetch[1];
    if (a & (size - 1)) {
        gba_fail(g, GBA_UNSUPPORTED);
        return false;
    }
    if (region - 8 < 6 && (a & 0x1ffffff) < g->size) {
        const uint8_t *page = gba_link(g, a, false);
        if (!page && !(page = cartridge(g, a)))
            return false;
        /* The prefetch buffer of the cartridge hides the waits of straight-line
         * code. An approximation: a real one runs dry after data accesses. */
        if (REG(0x204) & 0x4000)
            g->fetch[0] = g->fetch[1] = small ? 1 : 2;
        unsigned left = g->size - (a & 0x1ffffff & ~INSIDE);
        if (left < GBA_PAGE)
            left = (left + size - 1) & ~(size - 1);
        return window(g, page, a & ~INSIDE, left < GBA_PAGE ? left : GBA_PAGE);
    }
    if (region != 2 && region != 3 && region != 6) {
        if (a != 0x138 || (c->psr & 31) != 18)
            gba_fail(g, GBA_UNSUPPORTED);
        return false;
    }
    if (region == 3 && (a & 32767) < IWRAM_WINDOW) {
        const uint8_t *p = g->iwram + (a & 32767);
        if (c->pipe_pc != a ||
            (c->pipe[0] == fetch(p, small) && c->pipe[1] == fetch(p + size, small))) {
            c->pipe_pc = 0;
            return window(g, g->iwram, a & ~32767u, IWRAM_WINDOW);
        }
    }
    /* One instruction at a time through the pipeline: external RAM, video RAM,
     * the end of IWRAM and code that has just been overwritten. */
    if (c->pipe_pc != a) {
        c->pipe[0] = gba_data(g, a, size);
        c->pipe[1] = gba_data(g, a + size, size);
    }
    g->single = c->pipe[0];
    c->pipe[0] = c->pipe[1];
    c->pipe[1] = gba_data(g, a + 2 * size, size);
    c->pipe_pc = a + size;
    window(g, (const uint8_t *)&g->single, a, size);
    g->code_size = 0; /* A jump to the same instruction fetches it again. */
    return true;
}
/* The short way from one page of the cartridge to another that is linked: the region
 * and so the clocks stay. NULL leaves it to enter. */
static __attribute__((noinline)) const uint8_t *hop(gba_t *g, uint32_t a)
{
    const gba_link_t *l = &g->link[0][(a >> PAGE_BITS) & (GBA_LINKS - 1)];
    if (l->tag != a >> PAGE_BITS || g->code_size != GBA_PAGE || (a ^ g->code_pc) >> 24)
        return NULL;
    g->code_pc = a & ~INSIDE;
    g->code = (const uint8_t *)(l->base + g->code_pc);
    g->code_offset = 0u - (uint32_t)l->base;
    g->end = g->code + GBA_PAGE;
    return g->code + (a & INSIDE);
}
/* A whole run of words for LDM, STM, PUSH and POP, or NULL for the general way. */
static uint8_t *run_of(gba_t *g, uint32_t a, unsigned bytes, bool write)
{
    if (a & 3)
        return NULL;
    if (a >> 24 == 3)
        return (a & 32767) + bytes <= 32768 ? g->iwram + (a & 32767) : NULL;
    if ((a & INSIDE) + bytes > GBA_PAGE)
        return NULL;
    uint8_t *page = gba_link(g, a, write);
    return page ? page + (a & INSIDE) : NULL;
}

/* The familiar LDRH / CMP immediate / Bcc back to LDRH loop. The
 * destination cannot be the base. Allow only display status and VCOUNT,
 * both stable until the next display event. Avoid speculative bus reads. */
static bool polling(gba_t *g, const uint8_t *branch)
{
    const gba_cpu_t *c = &g->cpu;
    uint32_t a = address(g, branch);
    /* The clocks of this short cut are part of the timing: it holds for loops within
     * 1 KiB, whatever the size of a page is. */
    if ((a & 1023) < 4)
        return false;
    bool near = (a & INSIDE) >= 4;
    unsigned load = near ? fetch(branch - 4, true) : gba_look(g, a - 4, 2);
    unsigned compare = near ? fetch(branch - 2, true) : gba_look(g, a - 2, 2);
    unsigned d = load & 7, s = (load >> 3) & 7;
    if ((load & 0xf800) != 0x8800 || s == d || (compare >> 8) != (40 + d))
        return false;
    unsigned addr = c->r[s] + 2 * ((load >> 6) & 31);
    return addr == 0x4000006 || addr == 0x4000004;
}
/* Most programs spend the rest of a picture in a loop that waits for an interrupt,
 * often with calls in it. Such a loop is found at a jump back: from there one round
 * is watched, and when it comes to the same jump with the same registers and flags,
 * has read nothing that goes on by itself and has left every word of memory as it
 * was, each further round does the same. Then the processor sleeps until something
 * happens that it can notice, and gba_wake makes up for the time in whole rounds. */
enum { WAIT_MOST = 256 };
void gba_drop(gba_t *g)
{
    gba_loop_t *l = &g->loop;
    if (!l->watch)
        return;
    l->watch = false;
    l->left = l->wait;
    if (l->wait < WAIT_MOST)
        l->wait *= 2;
}
static inline bool registers_match(const gba_t *g)
{
    for (unsigned i = 0; i < 15; i++)
        if (g->loop.r[i] != g->cpu.r[i])
            return false;
    return true;
}
static __attribute__((noinline)) int round_trip(gba_t *g, uint32_t pc, unsigned next, int left)
{
    unsigned cycles = g->limit - left;
    gba_loop_t *l = &g->loop;
    uint32_t psr = packed(&g->cpu);
    l->left = 1;
    if (l->watch) {
        if (pc != l->pc || psr != l->psr || next != l->next ||
            !registers_match(g)) {
            /* A repeated branch with the same fetch timing but changing
             * registers or flags is often a copy or a countdown. After
             * 64 clocks let it run normally and sample it again later.
             * Other branches still get the full window for nested loops. */
            if (cycles - l->cycles > GBA_ROUND ||
                (l->pc == pc && l->next == next && cycles - l->cycles > GBA_REVISIT))
                gba_drop(g);
            return g->limit - cycles;
        }
        unsigned i = 0;
        g->cycles = cycles;
        while (i < l->words && gba_data(g, l->word[i].at, 4) == l->word[i].old)
            i++;
        if (i == l->words) {
            l->period = cycles - l->cycles;
            l->watch = false;
            l->wait = GBA_WAIT;
            l->left = ~0u;
            if (!l->looks) {
                l->asleep = true;
                l->cycles = cycles;
                g->limit = 0;
            } else {
                l->again = true;
                if (!l->events && cycles < g->limit)
                    cycles += (g->limit - 1 - cycles) / l->period * l->period;
            }
            return g->limit - cycles;
        }
        /* The first round may differ, by what lay on the stack. */
        if (cycles - l->first > GBA_ROUND) {
            gba_drop(g);
            return g->limit - cycles;
        }
    } else {
        l->first = cycles;
        for (unsigned i = 0; i < GBA_LINKS; i++)
            g->link[1][i].tag = ~0u;
    }
    memcpy(l->r, g->cpu.r, sizeof l->r);
    l->psr = psr;
    l->pc = pc;
    l->next = next;
    l->cycles = cycles;
    l->words = 0;
    l->looks = l->events = false;
    l->watch = true;
    return g->limit - cycles;
}
void gba_wake(gba_t *g)
{
    gba_loop_t *l = &g->loop;
    unsigned now = g->cycles, stop = g->stop, slept = now - l->cycles;
    l->asleep = false;
    if (slept) {
        /* The jump may lie in the line before: this clock starts at the last round. */
        g->cycles = 0;
        g->limit = g->stop = (slept - 1) % l->period + 1;
        l->left = ~0u;
        now -= g->limit;
        gba_execute(g);
        g->cycles += now;
    }
    g->stop = stop;
    l->left = 1;
}

/* A load or store of the inner loops. IWRAM first, then a page that has been used
 * before, then everything else. Clocks are added after the access: a timer counts
 * to the start of the instruction. */
static inline bool overwrites(const uint8_t *p, const uint8_t *ip)
{
    return (uintptr_t)p - (uintptr_t)ip + 3 < 11;
}
/* Keep one copy of each bus path for both interpreters on the LX7.
 * On a scanline IRQ, ARM, Thumb and the renderer can all run before
 * the next line. They share just 16 KiB of instruction cache. */
#if defined(__XTENSA__) && defined(__GNUC__) && !defined(__clang__)
#define COMPACT __attribute__((noinline, noclone, optimize("Os")))
#else
#define COMPACT __attribute__((noinline))
#endif
/* Return the bus value and the remaining clocks together. Keeping a
 * pointer to the clocks across calls would put them on the stack. */
typedef struct {
    uint32_t value;
    int left;
} loaded_t;
static COMPACT loaded_t read_bus(gba_t *g, uint32_t a, unsigned w, int left)
{
    g->cycles = g->limit - left;
    uint32_t v;
    if ((a & ~3u) == 0x04000200 || (a & ~3u) == 0x04000004) {
        g->loop.looks = true;
        const uint8_t *p = (const uint8_t *)g->io + (a & (1024 - w));
        v = w == 4 ? *(const word_t *)p : w == 2 ? *(const half_t *)p : *p;
    } else
        v = gba_look(g, a, w);
    return (loaded_t){v, g->limit - g->cycles - 1 - cost(g, a, w, false)};
}
/* Every caller knows the width. Let the hot loads in the interpreters
 * issue a single byte, halfword or word read. Only a miss needs a call.
 * The page links never cover I/O, so a timer or display read still sees
 * the cycle at which the instruction started. */
static ALWAYS uint32_t load(gba_t *g, uint32_t a, unsigned w, int *left)
{
    const uint8_t *p;
    if (a >> 24 == 3) {
        p = g->iwram + (a & (32768 - w));
        *left -= 2; /* IWRAM takes one bus cycle at every width. */
    } else {
        const gba_link_t *l = &g->link[0][(a >> PAGE_BITS) & (GBA_LINKS - 1)];
        if (UNLIKELY(l->tag != a >> PAGE_BITS)) {
            loaded_t got = read_bus(g, a, w, *left);
            *left = got.left;
            return got.value;
        }
        p = (const uint8_t *)(l->base + (a & (0u - w)));
        *left -= 1 + cost(g, a, w, false);
    }
    return w == 4 ? *(const word_t *)p : w == 2 ? *(const half_t *)p : *p;
}
typedef struct {
    int left;
    bool same; /* False when the program has overwritten what it has already fetched. */
} saved_t;
static __attribute__((noinline)) saved_t save_far(gba_t *g, uint32_t a, uint32_t v, unsigned w,
                                                  int left, const uint8_t *ip)
{
    unsigned region = a >> 24, clocks = g->wait[0][w == 4][region & 15];
    bool code = region == 3 && overwrites(g->iwram + (a & (32768 - w)), ip);
    if (code) {
        keep(g, ip);
        gba_drop(g);
    }
    g->cycles = g->limit - left;
    gba_store(g, a, v, w);
    return (saved_t){g->limit - g->cycles - clocks, !code};
}
static ALWAYS saved_t save(gba_t *g, uint32_t a, uint32_t v, unsigned w, int left,
                           const uint8_t *ip)
{
    unsigned region = a >> 24;
    uint8_t *p;
    if (region == 4 && w == 2 && !g->loop.watch &&
        ((a & ~3u) == 0x04000200 || (a & ~1u) == 0x04000208)) {
        /* Writes to IE, IF or IME end this instruction group. */
        if (a & 2)
            REG(0x202) &= ~v;
        else
            REG(a & 1022) = a & 8 ? v & 1 : v;
        g->cycles = g->limit - left;
        g->limit = 0;
        return (saved_t){-g->cycles - 1, true};
    }
    if (region == 3) {
        p = g->iwram + (a & (32768 - w));
        if (UNLIKELY(overwrites(p, ip) || g->loop.watch))
            return save_far(g, a, v, w, left, ip);
        left -= 1;
    } else {
        const gba_link_t *l = &g->link[1][(a >> PAGE_BITS) & (GBA_LINKS - 1)];
        if (UNLIKELY(l->tag != a >> PAGE_BITS || (w == 1 && region != 2)))
            return save_far(g, a, v, w, left, ip);
        video_write(g, region);
        p = (uint8_t *)(l->base + (a & (0u - w)));
        left -= g->wait[0][w == 4][region & 15];
    }
    if (w == 4)
        *(word_t *)p = v;
    else if (w == 2)
        *(half_t *)p = v;
    else
        *p = v;
    return (saved_t){left, true};
}
static unsigned count_of(unsigned list)
{
    list -= list >> 1 & 0x5555;
    list = (list & 0x3333) + (list >> 2 & 0x3333);
    list = (list + (list >> 4)) & 0x0f0f;
    return (list + (list >> 8)) & 31;
}
/* The plain cases of LDM and STM, and their clocks. 0 leaves the general way to do it. */
static unsigned run_words(gba_t *g, uint32_t a, unsigned list, unsigned count, bool load,
                          const uint8_t *ip)
{
    uint32_t *r = g->cpu.r;
    unsigned region = (a >> 24) & 15, first = g->wait[0][1][region];
    bool watch = g->loop.watch && !load;
    uint8_t *p = run_of(g, a, count * 4, !load && !watch);
    if (!p || (!load && p < ip + 8 && p + count * 4 > ip))
        return 0;
    word_t *w = (word_t *)p;
    if (load) {
        for (; list; list &= list - 1)
            r[__builtin_ctz(list)] = *w++;
        return 1 + first + (count - 1) * g->wait[1][1][region];
    }
    for (; list; list &= list - 1, a += 4, w++) {
        uint32_t v = r[__builtin_ctz(list)];
        if (!watch)
            *w = v;
        else if (*w != v) /* What stays as it was needs no entry in the log. */
            gba_store(g, a, v, 4);
    }
    return count * first;
}
static ALWAYS bool run(gba_t *g, uint32_t a, unsigned list, unsigned count, bool load,
                       const uint8_t *ip, int *left)
{
    g->cycles = g->limit - *left;
    unsigned clocks = run_words(g, a, list, count, load, ip);
    *left = g->limit - g->cycles - clocks;
    return clocks;
}
/* Thumb PUSH and POP move up to eight low registers and LR or PC. For
 * a stack in IWRAM the words cost one clock each. Walk the list in stack
 * order so there is no need to count the registers first. Leave a wrap,
 * a write under watch or a possible change to the pipeline to run_words. */
static ALWAYS bool stack(gba_t *g, unsigned list, bool load, const uint8_t *ip, int *left)
{
    enum { BYTES = 9 * 4 };
    uint32_t *r = g->cpu.r;
    unsigned a = r[13], off = a & 32767;
    if (UNLIKELY(a >> 24 != 3 || (a & 3) || (load ? off > 32768 - BYTES : off < BYTES)))
        return false;
    word_t *p = (word_t *)(g->iwram + off);
    if (load) {
        (*left)--;
        do {
            r[__builtin_ctz(list)] = *p++;
            list &= list - 1;
            a += 4;
            (*left)--;
        } while (list);
    } else {
        if (UNLIKELY(g->loop.watch || ((uintptr_t)p > (uintptr_t)ip &&
                                       (uintptr_t)p - BYTES < (uintptr_t)ip + 8)))
            return false;
        do {
            unsigned i = 31 - __builtin_clz(list);
            *--p = r[i];
            list ^= 1u << i;
            a -= 4;
            (*left)--;
        } while (list);
    }
    r[13] = a;
    return true;
}
/* What both inner loops do before and after a call that may change anything. */
static void before_call(gba_t *g, const uint8_t *ip, unsigned cycles)
{
    gba_cpu_t *c = &g->cpu;
    gba_drop(g);
    c->pc = address(g, ip);
    c->r[15] = c->pc + (c->psr & THUMB ? 2 : 4);
    keep(g, ip);
    c->data_bus = false;
    g->penalty = 0;
    g->cycles = cycles;
}
static unsigned jump_cost(const gba_t *g)
{
    unsigned word = !(g->cpu.psr & THUMB), region = (g->cpu.pc >> 24) & 15;
    return g->wait[0][word][region] + g->wait[1][word][region];
}
static unsigned after_call(gba_t *g, const uint8_t *ip)
{
    unsigned cycles = g->cycles + g->penalty;
    if (g->cpu.pc != address(g, ip)) {
        cycles += jump_cost(g);
        g->cpu.data_bus = false;
    }
    return cycles;
}

/* When no clocks are left or the window ends, the next handler is the way out and what
 * has been read is not used. A move under a condition costs the LX7 less than a branch,
 * which is taken half of the time or more. The memory after a window can be read. */
#define GOES_ON(left, ip, end) (((int)((ip) - (end)) & -(left)) < 0)
#define THUMB_NEXT(after, bus_)                                                                    \
    do {                                                                                           \
        left -= next;                                                                              \
        next = g->fetch[bus_];                                                                     \
        op = *(const half_t *)ip;                                                                  \
        d = op & 7;                                                                                \
        to = table[op >> 8];                                                                       \
        if (!GOES_ON(left, ip, end))                                                               \
            to = &&after;                                                                          \
        ip += 2;                                                                                   \
        goto *to;                                                                                  \
    } while (0)
/* A copy must run forward byte by byte, including when a previously
 * written byte is the next source. Stay inside two already mapped pages.
 * Leave the last iteration, the next loop observation and any instruction
 * crossing the event boundary to the interpreter. IWRAM contains the code,
 * so the EWRAM store cannot affect a pending instruction. */
static unsigned copy_run(gba_t *g, uint32_t from, uint32_t to, unsigned count, int *left,
                         unsigned core)
{
    if (to >> 24 != 2 || count < 3 || g->loop.watch || g->loop.left < 3)
        return 0;
    const gba_link_t *out = &g->link[1][(to >> PAGE_BITS) & (GBA_LINKS - 1)];
    if (out->tag != to >> PAGE_BITS)
        return 0;
    const uint8_t *read;
    uint32_t pattern = ~0u;
    unsigned src = from >> 24;
    if (src == 14 || src == 15) {
        if (g->identify || g->chip == GBA_EEPROM)
            return 0;
        unsigned offset = g->chip == GBA_SRAM ? from & 32767 : (from & 65535) + 65536 * g->bank;
        unsigned tag = SAVE_BASE + (offset >> PAGE_BITS);
        unsigned slot = g->resident[tag];
        if (slot) {
            read = g->pool + (slot - 1) * GBA_PAGE + (offset & INSIDE);
            g->stamp[slot - 1] = g->clock;
        } else {
            if (g->back[tag] && !(g->back[tag] & 0x8000))
                return 0;
            pattern = g->fill[tag];
            read = NULL;
        }
    } else {
        const gba_link_t *in = &g->link[0][(from >> PAGE_BITS) & (GBA_LINKS - 1)];
        if (src != 2 || in->tag != from >> PAGE_BITS)
            return 0;
        read = (const uint8_t *)(in->base + from);
    }
    /* The caller counts fetches, refills and interlocks. Add both data waits. */
    unsigned clocks = core + cost(g, from, 1, false) + 3;
    unsigned n = (*left - 1) / clocks;
    if (n >= count)
        n = count - 1;
    if (n >= g->loop.left)
        n = g->loop.left - 1;
    if (n > GBA_PAGE - (from & INSIDE))
        n = GBA_PAGE - (from & INSIDE);
    if (n > GBA_PAGE - (to & INSIDE))
        n = GBA_PAGE - (to & INSIDE);
    if (n < 2)
        return 0;
    uint8_t *write = (uint8_t *)(out->base + to);
    if (read)
        for (unsigned i = 0; i < n; i++)
            write[i] = read[i];
    else
        for (unsigned i = 0; i < n; i++)
            write[i] = pattern >> (((from + i) & 3) * 8);
    g->loop.left -= n;
    *left -= n * clocks;
    return n;
}

/* LDRB [address, -distance], STRB [address], #1, SUBS #1, BNE */
static __attribute__((noinline)) int arm_copy(gba_t *g, const uint8_t *ip, int left)
{
    const word_t *p = (const word_t *)ip;
    unsigned src = p[0], sub = p[2];
    unsigned a = src >> 16 & 15, t = src >> 12 & 15, d = src & 15, n = sub >> 12 & 15;
    if ((src & 0xfff00ff0) != 0xe7500000 || p[1] != (0xe4c00001 | (src & 0xff000)) ||
        sub != (0xe2500001 | n << 16 | n << 12) || a == 15 || t == 15 || d == 15 || n == 15 ||
        a == t || a == d || a == n || t == d || t == n || d == n)
        return left;
    uint32_t *r = g->cpu.r;
    unsigned k = copy_run(g, r[a] - r[d], r[a], r[n], &left, 7);
    if (k) {
        r[a] += k;
        const gba_link_t *l = &g->link[1][((r[a] - 1) >> PAGE_BITS) & (GBA_LINKS - 1)];
        r[t] = *(const uint8_t *)(l->base + r[a] - 1);
        r[n] = minus(&g->cpu, r[n] - k + 1, 1);
    }
    return left;
}

/* Two back-reference bytes per branch, with a pre-incrementing STRB.
 * The countdown is per pair or per byte. In the latter form a BEQ after
 * the first byte can exit the loop. Leave that exit to the interpreter. */
static __attribute__((noinline)) int arm_pairs(gba_t *g, const uint8_t *ip, int left, bool each)
{
    const word_t *p = (const word_t *)ip;
    unsigned src = p[0], sub = p[each ? 6 : 4], pair = each ? 4 : 2;
    unsigned a = src >> 16 & 15, t = src >> 12 & 15, d = src & 15, n = sub >> 12 & 15;
    if ((src & 0xfff00ff0) != 0xe7500000 || p[1] != (0xe5e00001 | (src & 0xff000)) ||
        p[pair] != src || p[pair + 1] != p[1] || sub != (0xe2500001 | n << 16 | n << 12) ||
        (each && (p[2] != sub || p[3] >> 24 != 0x0a)) ||
        a == 15 || t == 15 || d == 15 || n == 15 || a == t || a == d || a == n || t == d ||
        t == n || d == n || g->loop.watch)
        return left;
    uint32_t *r = g->cpu.r;
    unsigned from = r[a] - r[d], to = r[a] + 1;
    unsigned region = to >> 24;
    if ((region != 2 && region != 3) || from >> 24 != region || r[n] < 3)
        return left;
    /* Six or eight fetches, one refill, two load interlocks, four data accesses. */
    unsigned clocks = 10 + 2 * each + (region == 2 ? 12 : 4);
    unsigned k = (left - 1) / clocks;
    if (k >= g->loop.left)
        k = g->loop.left - 1;
    if (k > ((r[n] - 1) >> each))
        k = (r[n] - 1) >> each;
    const uint8_t *read;
    uint8_t *write;
    if (region == 3) {
        unsigned src_at = from & 32767, at = to & 32767;
        if (at + 2 * k > 32768 || src_at + 2 * k > 32768)
            return left;
        write = g->iwram + at;
        read = g->iwram + src_at;
        if (write < ip + (each ? 32 : 24) && write + 2 * k > ip)
            return left;
    } else {
        const gba_link_t *in = &g->link[0][(from >> PAGE_BITS) & (GBA_LINKS - 1)];
        const gba_link_t *out = &g->link[1][(to >> PAGE_BITS) & (GBA_LINKS - 1)];
        if (in->tag != from >> PAGE_BITS || out->tag != to >> PAGE_BITS ||
            (from & INSIDE) + 2 * k > GBA_PAGE || (to & INSIDE) + 2 * k > GBA_PAGE)
            return left;
        read = (const uint8_t *)(in->base + from);
        write = (uint8_t *)(out->base + to);
    }
    if (k < 2)
        return left;
    for (unsigned i = 0; i < 2 * k; i++)
        write[i] = read[i];
    r[a] += 2 * k;
    r[t] = write[2 * k - 1];
    r[n] = minus(&g->cpu, r[n] - (k << each) + 1, 1);
    g->loop.left -= k;
    return left - k * clocks;
}

/* LDRB, STRB, ADDS #1 to both pointers, SUBS #1, CMP, BNE */
static __attribute__((noinline)) int thumb_copy(gba_t *g, const uint8_t *ip, int left)
{
    const half_t *p = (const half_t *)ip;
    unsigned t = p[0] & 7, a = p[0] >> 3 & 7, b = p[1] >> 3 & 7;
    unsigned n = p[4] >> 8 & 7, end = p[5] >> 3 & 7;
    if ((p[0] & 0xffc0) != 0x7800 || (p[1] & 0xffc7) != (0x7000 | t) ||
        p[2] != (0x3001 | a << 8) || p[3] != (0x3001 | b << 8) ||
        p[4] != (0x3801 | n << 8) || (p[5] & 0xffc7) != (0x4280 | n) ||
        a == b || a == t || a == n || a == end || b == t || b == n || b == end ||
        t == n || t == end || n == end)
        return left;
    uint32_t *r = g->cpu.r;
    unsigned k = copy_run(g, r[a], r[b], r[n] - r[end], &left, 10);
    if (k) {
        r[a] += k;
        r[b] += k;
        const gba_link_t *l = &g->link[1][((r[b] - 1) >> PAGE_BITS) & (GBA_LINKS - 1)];
        r[t] = *(const uint8_t *)(l->base + r[b] - 1);
        r[n] -= k;
        minus(&g->cpu, r[n], r[end]);
    }
    return left;
}

/* A Thumb byte copy with the source, destination and countdown spilled
 * to three consecutive words on the stack. The internal BNE passes the
 * exit while the old count is nonzero. Neither stack nor destination may
 * change the instruction stream. Recheck all executed halfwords at entry. */
static __attribute__((noinline)) int stack_copy(gba_t *g, const uint8_t *ip, int left)
{
    const half_t *p = (const half_t *)ip;
    unsigned base = p[0] >> 3 & 7;
    if (base < 4 || p[0] != (0x6880 | base << 3) || p[1] != 0x1e41 || p[2] != 0x1c08 ||
        p[3] != (0x6080 | base << 3) || p[4] != 0x2101 || p[5] != 0x42c8 || p[6] != 0xd100 ||
        p[8] != (0x1d00 | base << 3) || p[9] != 0x6801 || p[10] != (0x6802 | base << 3) ||
        p[11] != 0x7813 || p[12] != 0x700b || p[13] != 0x3201 || p[14] != (0x6002 | base << 3) ||
        p[15] != 0x3101 || p[16] != 0x6001)
        return left;
    uint32_t *r = g->cpu.r;
    unsigned frame = r[base], at = frame & 32767;
    if (frame >> 24 != 3 || (at & 3) || at > 32768 - 12)
        return left;
    word_t *args = (word_t *)(g->iwram + at);
    if ((uintptr_t)args + 12 > (uintptr_t)ip && (uintptr_t)args < (uintptr_t)ip + 36)
        return left;
    unsigned from = args[0], to = args[1];
    /* 17 fetches, two refills, four interlocks and six IWRAM accesses. */
    unsigned k = copy_run(g, from, to, args[2], &left, 31);
    if (k) {
        args[0] = r[2] = from + k;
        args[1] = r[1] = plus_small(&g->cpu, to + k - 1, 1);
        args[2] -= k;
        r[0] = frame + 4;
        const gba_link_t *l = &g->link[1][((to + k - 1) >> PAGE_BITS) & (GBA_LINKS - 1)];
        r[3] = *(const uint8_t *)(l->base + to + k - 1);
    }
    return left;
}

/* LDRH timer, CMP immediate, BLS back. A free-running counter advances
 * predictably until the comparison fails. Run only whole taken rounds
 * before that change, the next event and the next loop observation.
 * Sync every timer to the last load, just as the individual reads would. */
static __attribute__((noinline)) int timer_wait(gba_t *g, const uint8_t *ip, int left)
{
    const half_t *p = (const half_t *)ip;
    unsigned op = p[0], d = op & 7, s = op >> 3 & 7;
    if ((op & 0xf800) != 0x8800 || s == d || (p[1] >> 8) != 40 + d || g->loop.watch)
        return left;
    unsigned off = g->cpu.r[s] + 2 * (op >> 6 & 31) - 0x04000100u;
    if (off & ~12u)
        return left;
    unsigned i = off / 4, control = REG(258 + off);
    unsigned value = REG(256 + off), last = p[1] & 255;
    if (!(g->timers & (1u << i)) || (control & 4) || value > last)
        return left;
    unsigned now = g->limit - left, elapsed = now - g->timed;
    unsigned shift = gba_prescale(control);
    if (g->ticks[i] >= (1u << shift))
        return left;
    unsigned until = ((last + 1 - value) << shift) - g->ticks[i];
    if (until <= elapsed)
        return left;
    unsigned room = until - elapsed;
    if (room > (unsigned)left)
        room = left;
    unsigned jump = g->fetch[0] + g->jump;
    unsigned period = jump + g->fetch[0] + 2 + g->fetch[1];
    unsigned n = (room - 1) / period;
    if (n >= g->loop.left)
        n = g->loop.left - 1;
    if (n < 2)
        return left;
    g->cycles = now + (n - 1) * period + jump;
    gba_sync(g);
    g->cpu.r[d] = REG(256 + off);
    minus_small(&g->cpu, g->cpu.r[d], last);
    g->loop.left -= n;
    return left - n * period;
}

static __attribute__((noinline)) void thumb(gba_t *g)
{
    /* The handlers by the upper byte of the instruction. */
    static const void *const table[256] = {
        [0x00 ... 0x07] = &&op_00,
        [0x08 ... 0x0f] = &&op_08,
        [0x10 ... 0x17] = &&op_10,
        [0x18 ... 0x19] = &&op_18,
        [0x1a ... 0x1b] = &&op_1a,
        [0x1c ... 0x1d] = &&op_1c,
        [0x1e ... 0x1f] = &&op_1e,
        [0x20 ... 0x27] = &&op_20,
        [0x28 ... 0x2f] = &&op_28,
        [0x30 ... 0x37] = &&op_30,
        [0x38 ... 0x3f] = &&op_38,
        [0x40 ... 0x43] = &&op_40,
        [0x44 ... 0x47] = &&op_44,
        [0x48 ... 0x4f] = &&op_48,
        [0x50 ... 0x51] = &&op_50,
        [0x52 ... 0x53] = &&op_52,
        [0x54 ... 0x55] = &&op_54,
        [0x56 ... 0x57] = &&op_56,
        [0x58 ... 0x59] = &&op_58,
        [0x5a ... 0x5b] = &&op_5a,
        [0x5c ... 0x5d] = &&op_5c,
        [0x5e ... 0x5f] = &&op_5e,
        [0x60 ... 0x67] = &&op_60,
        [0x68 ... 0x6f] = &&op_68,
        [0x70 ... 0x77] = &&op_70,
        [0x78 ... 0x7f] = &&op_78,
        [0x80 ... 0x87] = &&op_80,
        [0x88 ... 0x8f] = &&op_88,
        [0x90 ... 0x97] = &&op_90,
        [0x98 ... 0x9f] = &&op_98,
        [0xa0 ... 0xa7] = &&op_a0,
        [0xa8 ... 0xaf] = &&op_a8,
        [0xb0] = &&op_b0,
        [0xb1 ... 0xb3] = &&op_bad,
        [0xb4 ... 0xb5] = &&op_b4,
        [0xb6 ... 0xbb] = &&op_bad,
        [0xbc ... 0xbd] = &&op_bc,
        [0xbe ... 0xbf] = &&op_bad,
        [0xc0 ... 0xcf] = &&op_c0,
        [0xd0] = &&op_d0,
        [0xd1] = &&op_d1,
        [0xd2] = &&op_d2,
        [0xd3] = &&op_d3,
        [0xd4 ... 0xd9] = &&op_d4,
        [0xda] = &&op_da,
        [0xdb] = &&op_db,
        [0xdc ... 0xde] = &&op_dc,
        [0xdf] = &&op_df,
        [0xe0 ... 0xe7] = &&op_e0,
        [0xe8 ... 0xef] = &&op_bad,
        [0xf0 ... 0xf7] = &&op_f0,
        [0xf8 ... 0xff] = &&op_f8,
    };
    gba_cpu_t *c = &g->cpu;
    uint32_t *r = c->r, a, v, t;
    const uint8_t *ip, *end, *to;
    unsigned next, op, d;
    int left;
    saved_t s;
    bool bus;
again:
    if (!enter(g))
        return;
    ip = g->ip;
    end = g->end;
    next = g->fetch[c->data_bus];
    left = g->limit - g->cycles;
dispatch:
    op = *(const half_t *)ip;
    ip += 2;
    d = op & 7;
    goto *table[op >> 8];
op_00: {
    unsigned n = op >> 6;
    v = r[(op >> 3) & 7];
    if (n) {
        c->carry = (v >> (32 - n)) & 1;
        v <<= n;
    }
    r[d] = v;
    nz(c, v);
    /* Extend a byte or halfword with a pair of shifts. */
    if (left > (int)next && ip < end) {
        unsigned following = fetch(ip, true);
        if (following - 0x0800u < 0x1000u) {
            left -= next;
            next = g->fetch[0];
            op = following;
            d = op & 7;
            ip += 2;
            if (op < 0x1000)
                goto op_08;
            goto op_10;
        }
    }
    THUMB_NEXT(at_plain, 0);
}
op_08: {
    unsigned n = ((op >> 6) - 1) & 31;
    v = r[(op >> 3) & 7] >> n;
    c->carry = v & 1;
    v >>= 1;
    r[d] = v;
    nz(c, v);
    THUMB_NEXT(at_plain, 0);
}
op_10: {
    unsigned n = ((op >> 6) - 1) & 31;
    v = (uint32_t)((int32_t)r[(op >> 3) & 7] >> n);
    c->carry = v & 1;
    v = (uint32_t)((int32_t)v >> 1);
    goto result;
}
op_18:
    r[d] = plus(c, r[(op >> 3) & 7], r[(op >> 6) & 7]);
    THUMB_NEXT(at_plain, 0);
op_1a:
    r[d] = minus(c, r[(op >> 3) & 7], r[(op >> 6) & 7]);
    goto plain;
op_1c:
    r[d] = plus_small(c, r[(op >> 3) & 7], (op >> 6) & 7);
    THUMB_NEXT(at_plain, 0);
op_1e:
    r[d] = minus_small(c, r[(op >> 3) & 7], (op >> 6) & 7);
    THUMB_NEXT(at_plain, 0);
op_20:
    d = (op >> 8) & 7;
    v = op & 255;
    r[d] = v;
    nz(c, v);
    THUMB_NEXT(at_plain, 0);
op_28:
    minus_small(c, r[(op >> 8) & 7], op & 255);
    goto compared;
op_30:
    d = (op >> 8) & 7;
    r[d] = plus_small(c, r[d], op & 255);
    THUMB_NEXT(at_plain, 0);
op_38:
    d = (op >> 8) & 7;
    r[d] = minus_small(c, r[d], op & 255);
    THUMB_NEXT(at_plain, 0);
op_40: {
    uint32_t b = r[(op >> 3) & 7];
    unsigned k = (op >> 6) & 15;
    v = r[d];
    switch (k) {
    case 0:
        v &= b;
        break;
    case 1:
        v ^= b;
        break;
    case 2:
    case 3:
    case 4:
    case 7: {
        shifted_t by = shift(v, k == 7 ? 3 : k - 2, b & 255, false, c->carry);
        v = by.v;
        c->carry = by.carry;
        break;
    }
    case 5:
        r[d] = with_carry(c, v, b, true);
        goto plain;
    case 6:
        r[d] = with_carry(c, v, ~b, true);
        goto plain;
    case 8:
        nz(c, v & b);
        goto plain;
    case 9:
        r[d] = minus(c, 0, b);
        goto plain;
    case 10:
        minus(c, v, b);
        goto compared;
    case 11:
        plus(c, v, b);
        goto plain;
    case 12:
        v |= b;
        break;
    case 13:
        v *= b;
        left--;
        break;
    case 14:
        v &= ~b;
        break;
    case 15:
        v = ~b;
        break;
    }
    goto result;
}
op_44: {
    r[15] = address(g, ip) + 2;
    d |= (op >> 4) & 8;
    t = r[(op >> 3) & 15];
    unsigned k = (op >> 8) & 3;
    if (k == 1) {
        minus(c, r[d], t);
        goto plain;
    }
    bus = false;
    if (k == 3) {
        if (t & 1)
            goto jump;
        c->psr &= ~THUMB;
        goto far;
    }
    if (!k)
        t += r[d];
    if (d == 15)
        goto jump;
    r[d] = t;
    goto plain;
}
op_48:
    d = (op >> 8) & 7;
    a = ((address(g, ip) + 2) & ~3u) + (op & 255) * 4;
    t = a - g->code_pc;
    if (t < g->code_size) {
        r[d] = *(const word_t *)(g->code + t);
        left -= 1 + g->wait[0][1][(a >> 24) & 15];
        goto data;
    }
    goto load_word;
op_50:
    a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
    goto store_word;
op_52:
    a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
    goto store_half;
op_54:
    a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
    goto store_byte;
op_56:
    a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
    r[d] = (uint32_t)(int8_t)load(g, a, 1, &left);
    goto data;
op_58:
    a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
    goto load_word;
op_5a:
    a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
    goto load_half;
op_5c:
    a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
    goto load_byte;
op_5e:
    a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
    r[d] = a & 1 ? (uint32_t)(int8_t)load(g, a, 1, &left)
                 : (uint32_t)(int16_t)load(g, a, 2, &left);
    goto data;
op_60:
    a = r[(op >> 3) & 7] + ((op >> 4) & 124);
    goto store_word;
op_68:
    a = r[(op >> 3) & 7] + ((op >> 4) & 124);
    goto load_word;
op_70:
    a = r[(op >> 3) & 7] + ((op >> 6) & 31);
    goto store_byte;
op_78:
    a = r[(op >> 3) & 7] + ((op >> 6) & 31);
    goto load_byte;
op_80:
    a = r[(op >> 3) & 7] + ((op >> 5) & 62);
    goto store_half;
op_88:
    a = r[(op >> 3) & 7] + ((op >> 5) & 62);
    goto load_half;
op_90:
    d = (op >> 8) & 7;
    a = r[13] + (op & 255) * 4;
    goto store_word;
op_98:
    d = (op >> 8) & 7;
    a = r[13] + (op & 255) * 4;
    goto load_word;
op_a0:
    r[(op >> 8) & 7] = ((address(g, ip) + 2) & ~3u) + (op & 255) * 4;
    goto plain;
op_a8:
    r[(op >> 8) & 7] = r[13] + (op & 255) * 4;
    goto plain;
op_b0:
    r[13] += op & 128 ? 0u - (op & 127) * 4 : (op & 127) * 4;
    goto plain;
op_b4: {
    unsigned list = (op & 255) | (op & 256) << 6;
    if (list && stack(g, list, false, ip, &left))
        goto data;
    unsigned count = count_of(list);
    a = r[13] - count * 4;
    if (list && run(g, a, list, count, false, ip, &left)) {
        r[13] = a;
        goto data;
    }
    before_call(g, ip, g->limit - left);
    multiple(g, r[13], 13, list, false, false, true, true, false);
    goto called;
}
op_bc: {
    unsigned list = (op & 255) | (op & 256) << 7;
    if (!list || !stack(g, list, true, ip, &left)) {
        unsigned count = count_of(list);
        a = r[13];
        if (!list || !run(g, a, list, count, true, ip, &left)) {
            before_call(g, ip, g->limit - left);
            multiple(g, a, 13, list, true, true, false, true, false);
            goto called;
        }
        r[13] = a + count * 4;
    }
    if (!(op & 256)) {
        /* POP followed by BX, including the usual return via a low
         * register. Check the deadline with POP's data cycles paid. */
        if (left > (int)next && ip < end && (fetch(ip, true) & 0xff87) == 0x4700) {
            op = fetch(ip, true);
            ip += 2;
            left -= next;
            next = g->fetch[1];
            goto op_44;
        }
        goto data;
    }
    t = r[15];
    bus = true;
    goto jump;
}
op_c0: {
    unsigned list = op & 255, count = count_of(list), base = (op >> 8) & 7;
    bool in = op & 2048, listed = list >> base & 1;
    a = r[base];
    if (list && (in || !listed) && run(g, a, list, count, in, ip, &left)) {
        if (!listed)
            r[base] = a + count * 4;
        goto data;
    }
    before_call(g, ip, g->limit - left);
    multiple(g, a, base, list, in, true, false, !in || !listed, false);
    goto called;
}
/* The most frequent consumers of a comparison are short branches.
 * Reuse the flags and fetch without a second indirect dispatch. */
compared:
    left -= next;
    next = g->fetch[0];
    if (!GOES_ON(left, ip, end)) {
        c->data_bus = false;
        goto leave;
    }
    op = fetch(ip, true);
    d = op & 7;
    ip += 2;
    if (op >> 10 != 0x34)
        goto *table[op >> 8];
    if ((op & 512 ? c->carry : !c->zero) != ((op >> 8) & 1))
        goto branch;
    goto plain;
op_d0:
    if (!c->zero)
        goto branch;
    THUMB_NEXT(at_plain, 0);
op_d1:
    if (c->zero)
        goto branch;
    THUMB_NEXT(at_plain, 0);
op_d2:
    if (c->carry)
        goto branch;
    goto plain;
op_d3:
    if (!c->carry)
        goto branch;
    goto plain;
op_da:
    if ((int32_t)(c->neg ^ c->over) >= 0)
        goto branch;
    goto plain;
op_db:
    if ((int32_t)(c->neg ^ c->over) < 0)
        goto branch;
    goto plain;
op_d4:
op_dc:
    if (cond(c, (op >> 8) & 15))
        goto branch;
    goto plain;
op_df:
    before_call(g, ip, g->limit - left);
    gba_swi(g, op & 255);
    goto called;
op_e0:
    to = ip + 2 + (int32_t)sign_ext(op & 2047, 11) * 2;
    if (op == 0xe7fe && !g->timers)
        goto still;
    goto taken;
op_f0:
    r[14] = address(g, ip) + 2 + (sign_ext(op & 2047, 11) << 12);
    /* Both halves of a long call when no event falls between them. */
    if (left > (int)next && ip < end && fetch(ip, true) >= 0xf800) {
        op = fetch(ip, true);
        left -= next;
        next = g->fetch[0];
        ip += 2;
        goto op_f8;
    }
    goto plain;
op_f8:
    t = r[14] + (op & 2047) * 2;
    r[14] = address(g, ip) | 1;
    bus = false;
    goto jump;
op_bad:
    gba_fail(g, GBA_UNSUPPORTED);
    goto plain;
    result:
    r[d] = v;
    nz(c, v);
plain:
    THUMB_NEXT(at_plain, 0);
at_plain:
    ip -= 2;
    c->data_bus = false;
    goto leave;

load_word:
    v = load(g, a, 4, &left);
    if (a & 3)
        v = rotate(v, 8 * (a & 3));
    r[d] = v;
    THUMB_NEXT(at_data, 1);
load_half:
    v = load(g, a, 2, &left);
    if (a & 1)
        v = rotate(v, 8);
    r[d] = v;
    THUMB_NEXT(at_data, 1);
load_byte:
    r[d] = load(g, a, 1, &left);
    THUMB_NEXT(at_data, 1);
store_word:
    s = save(g, a, r[d], 4, left, ip);
    goto saved;
store_half:
    s = save(g, a, r[d], 2, left, ip);
    goto saved;
store_byte:
    s = save(g, a, r[d], 1, left, ip);
    goto saved;
saved:
    left = s.left;
    if (LIKELY(s.same))
        goto data;
    left -= next;
    c->data_bus = true;
    c->pc = address(g, ip);
    goto stop;
data:
    THUMB_NEXT(at_data, 1);
at_data:
    ip -= 2;
    c->data_bus = true;
leave:
    c->pc = address(g, ip);
    if (left <= 0)
        keep(g, ip);
    else if (ip == end)
        goto near;
stop:
    g->cycles = g->limit - left;
    if (left > 0 && (c->psr & THUMB))
        goto again;
    return;
near:
    ip = hop(g, c->pc);
    if (!ip)
        goto stop;
    end = g->end;
    next = g->fetch[c->data_bus];
    goto dispatch;
called:
    left = g->limit - after_call(g, ip) - next;
    goto stop;

branch:
    to = ip + 2 + (int8_t)op * 2;
taken:
    if (to < ip && !--g->loop.left) {
        left = round_trip(g, address(g, ip) - 2, next, left);
        if (g->loop.asleep) {
            ip -= 2;
            goto sleep;
        }
    }
    if (!g->timers && (op & 0xf0ff) == 0xd0fc && g->code != g->iwram && polling(g, ip - 2))
        goto still;
    if ((uintptr_t)to - (uintptr_t)g->code >= g->code_size || to == ip) {
        t = address(g, to);
        bus = false;
        goto far;
    }
    if (op == 0xd9fc && left > 16 && next == g->fetch[0] && g->loop.left > 2)
        left = timer_wait(g, to, left);
    if (op == 0xd1f8 && left > 40 && g->code == g->iwram && g->loop.left > 2)
        left = thumb_copy(g, to, left);
    if (op == 0xe7ed && left > 70 && g->code == g->iwram && g->loop.left > 2)
        left = stack_copy(g, to, left);
local:
    left -= next + g->jump;
    next = g->fetch[0];
#if GBA_JIT
    if ((uintptr_t)ip - (uintptr_t)to - 10u <= 40u && left > 12 && g->jit) {
        gba_chunk_t block = gba_jit_run(g, to, left, next, true);
        to = block.ip;
        left = block.left;
        next = block.next;
    }
#endif
    ip = to;
    if (left > 0)
        goto dispatch;
    c->data_bus = false;
    c->pipe_pc = 0;
    c->pc = address(g, ip);
    goto stop;
sleep: /* In front of the jump that closes the round. */
    c->data_bus = next != g->fetch[0];
    c->pipe_pc = 0;
    c->pc = address(g, ip);
    goto stop;
still: /* Nothing but the next display event can end this. */
    left = g->limit - g->stop;
    c->data_bus = false;
    c->pipe_pc = 0;
    c->pc = address(g, to);
    goto stop;
jump:
    t &= ~1u;
    if (t - g->code_pc < g->code_size) {
        to = g->code + (t - g->code_pc);
        if (to != ip)
            goto local;
    }
far:
    c->pc = t & (c->psr & THUMB ? ~1u : ~3u);
    c->pipe_pc = 0;
    left -= next;
    if (c->pc != address(g, ip)) {
        left -= jump_cost(g);
        bus = false;
    }
    c->data_bus = bus;
    if (left > 0 && (c->psr & THUMB))
        goto near;
    goto stop;
}

/* The second operand of a calculation when it is shifted. By a register that takes a
 * clock more, and so pc is seen one further. */
static __attribute__((noinline)) shifted_t operand(gba_cpu_t *c, uint32_t op)
{
    uint32_t v = c->r[op & 15];
    unsigned kind = (op >> 5) & 3, n = (op >> 7) & 31;
    if (op & 16) {
        n = c->r[(op >> 8) & 15] & 255;
        if ((op & 15) == 15)
            v += 4;
        if (((op >> 16) & 15) == 15)
            c->r[15] += 4;
        return shift(v, kind, n, false, c->carry);
    }
    if (!n)
        return shift(v, kind, n, true, c->carry);
    if (kind == 0)
        return (shifted_t){v << n, v << (n - 1) >> 31};
    if (kind == 3) {
        v = rotate(v, n);
        return (shifted_t){v, v >> 31};
    }
    return (shifted_t){kind == 1 ? v >> n : (uint32_t)((int32_t)v >> n), v >> (n - 1) & 1};
}

#define ARM_NEXT(after, bus_)                                                                      \
    do {                                                                                           \
        left -= next;                                                                              \
        next = g->fetch[bus_];                                                                     \
        op = *(const word_t *)ip;                                                                  \
        to = table[(op >> 20) & 255];                                                              \
        if (op >> 28 != 14)                                                                        \
            to = &&conditional;                                                                    \
        if (!GOES_ON(left, ip, end))                                                               \
            to = &&after;                                                                          \
        ip += 4;                                                                                   \
        r[15] = address(g, ip) + 4;                                                                \
        goto *to;                                                                                  \
    } while (0)
/* The registers of an instruction by their place. A variable for the second would take
 * one of the six registers of the LX7 that outlive a call. */
#define FIRST  r[(op >> 16) & 15]
#define SECOND ((op >> 12) & 15)
static COMPACT void arm(gba_t *g)
{
    /* The handlers by bits 20 to 27 of the instruction. */
#define BOTH(at, name)      [at] = &&name##_register, [(at) + 32] = &&name##_number
#define PAIR(at, name)      BOTH(at, name), BOTH((at) + 1, name##s)
#define MISC(at, name)      [at] = &&misc, [(at) + 32] = &&special, BOTH((at) + 1, name)
    static const void *const table[256] = {
        PAIR(0x00, and),
        PAIR(0x02, eor),
        PAIR(0x04, sub),
        PAIR(0x06, rsb),
        PAIR(0x08, add),
        BOTH(0x0a, adc),
        BOTH(0x0b, adc),
        BOTH(0x0c, sbc),
        BOTH(0x0d, sbc),
        BOTH(0x0e, rsc),
        BOTH(0x0f, rsc),
        MISC(0x10, tst),
        MISC(0x12, teq),
        MISC(0x14, cmp),
        MISC(0x16, cmn),
        PAIR(0x18, orr),
        PAIR(0x1a, mov),
        PAIR(0x1c, bic),
        PAIR(0x1e, mvn),
        [0x40 ... 0x5f] = &&at_number,
        [0x60 ... 0x7f] = &&at_register,
        [0x80 ... 0x9f] = &&block,
        [0xa0 ... 0xbf] = &&branch,
        [0xc0 ... 0xef] = &&bad,
        [0xf0 ... 0xff] = &&service,
    };
    gba_cpu_t *c = &g->cpu;
    uint32_t *r = c->r, op, a, b, v, t;
    const uint8_t *ip, *end, *to;
    unsigned next, n;
    int left;
    saved_t saved;
    bool bus;
again:
    if (!enter(g))
        return;
    ip = g->ip;
    end = g->end;
    next = g->fetch[c->data_bus];
    left = g->limit - g->cycles;
dispatch:
    op = *(const word_t *)ip;
    ip += 4;
    r[15] = address(g, ip) + 4;
    if (op >> 28 == 14)
        goto *table[(op >> 20) & 255];
conditional:
    n = op >> 28;
    if (n < 2) {
        if ((c->zero != 0) != n) {
#if GBA_JIT
            /* A conditional branch not taken in an IWRAM routine can
             * introduce a long straight run of ARM data processing. */
            if ((op & 0x0f000000) == 0x0a000000 && left > 12 && ip < end &&
                g->code == g->iwram && g->jit) {
                gba_chunk_t block = gba_jit_run(g, ip, left - next, g->fetch[0], false);
                ip = block.ip;
                left = block.left;
                next = block.next;
                goto dispatch;
            }
#endif
            goto plain;
        }
    } else if (n >> 1 == 2) {
        if (c->neg >> 31 == (n & 1))
            goto plain;
    } else if (!cond(c, n))
        goto plain;
    goto *table[(op >> 20) & 255];

misc: /* TST and the like without S are other instructions. */
    if ((op & 0x90) == 0x90)
        goto extra;
    if ((op & 0x0ffffff0) != 0x012fff10)
        goto special;
    t = r[op & 15];
    bus = false;
    if (t & 1)
        c->psr |= THUMB;
    goto far;
/* A calculation comes in two shapes: with a register that may be shifted and with a
 * number. Those that set the flags without counting take the carry of the shift. */
#define REGISTER(keep_, fast_)                                                                     \
    b = r[op & 15];                                                                                \
    if (op & 0xff0) {                                                                              \
        if ((op & 0x90) == 0x90)                                                                   \
            goto extra;                                                                            \
        unsigned shift_by = (op >> 7) & 31;                                                        \
        if (fast_ && !(op & 16) && shift_by) {                                                     \
            unsigned kind = (op >> 5) & 3;                                                         \
            if (keep_)                                                                             \
                c->carry = (b >> (kind ? shift_by - 1 : 32 - shift_by)) & 1;                       \
            if (kind == 2)                                                                         \
                b = (uint32_t)((int32_t)b >> shift_by);                                            \
            else if (!kind)                                                                        \
                b <<= shift_by;                                                                    \
            else                                                                                   \
                b = kind == 1 ? b >> shift_by : rotate(b, shift_by);                               \
        } else {                                                                                   \
            shifted_t by = operand(c, op);                                                         \
            b = by.v;                                                                              \
            if (keep_)                                                                             \
                c->carry = by.carry;                                                               \
        }                                                                                          \
    }
#define NUMBER(keep_)                                                                              \
    b = rotate(op & 255, (op >> 7) & 30);                                                          \
    if (keep_ && (op & 0xf00))                                                                     \
        c->carry = b >> 31;
/* Keep the common immediate shifts in the handlers that use them most.
 * A zero field, register shifts and the extra instruction formats still go
 * through the general path. */
#define CALCULATE_(name, keep_, calculation, next_, fast_)                                         \
    name##_register : REGISTER(keep_, fast_) b = calculation;                                      \
    goto next_;                                                                                    \
    name##_number : NUMBER(keep_) b = calculation;                                                 \
    goto next_;
#define CALCULATE(...) CALCULATE_(__VA_ARGS__, false)
#define DIRECT(...)    CALCULATE_(__VA_ARGS__, true)
    CALCULATE(and, false, FIRST & b, put)
    CALCULATE(eor, false, FIRST ^ b, put)
    CALCULATE(sub, false, FIRST - b, put)
    CALCULATE(rsb, false, b - FIRST, put)
    CALCULATE(add, false, FIRST + b, put)
    CALCULATE(orr, false, FIRST | b, put)
    DIRECT(mov, false, b, put)
    DIRECT(bic, false, FIRST & ~b, put)
    CALCULATE(mvn, false, ~b, put)
    CALCULATE(ands, true, FIRST & b, logic)
    CALCULATE(eors, true, FIRST ^ b, logic)
    CALCULATE(orrs, true, FIRST | b, logic)
    DIRECT(movs, true, b, logic)
    CALCULATE(bics, true, FIRST & ~b, logic)
    CALCULATE(mvns, true, ~b, logic)
    DIRECT(subs, false, minus(c, FIRST, b), flagged)
    CALCULATE(rsbs, false, minus(c, b, FIRST), flagged)
    DIRECT(adds, false, plus(c, FIRST, b), flagged)
    CALCULATE(adc, false, with_carry(c, FIRST, b, op & (1 << 20)), carried)
    CALCULATE(sbc, false, with_carry(c, FIRST, ~b, op & (1 << 20)), carried)
    CALCULATE(rsc, false, with_carry(c, b, ~FIRST, op & (1 << 20)), carried)
    CALCULATE(tst, true, FIRST & b, test)
    CALCULATE(teq, true, FIRST ^ b, test)
    CALCULATE(cmp, false, minus(c, FIRST, b), compared)
    CALCULATE(cmn, false, plus(c, FIRST, b), compared)

carried:
    if (!(op & (1 << 20)))
        goto put;
    goto flagged;
logic:
    nz(c, b);
flagged:
    if (SECOND != 15) {
        r[SECOND] = b;
        ARM_NEXT(at_plain, 0);
    }
    before_call(g, ip, g->limit - left);
    restore(g);
    left = g->limit - g->cycles;
    goto to_pc;
test:
    nz(c, b);
compared:
    if (SECOND != 15)
        ARM_NEXT(at_plain, 0);
    before_call(g, ip, g->limit - left);
    restore(g);
    goto called;
put:
    if (SECOND != 15) {
        r[SECOND] = b;
        ARM_NEXT(at_plain, 0);
    }
to_pc:
    t = b;
    bus = false;
    goto far;

at_register: {
    t = r[op & 15];
    if (op & 0xff0)
        t = shift(t, (op >> 5) & 3, (op >> 7) & 31, true, c->carry).v;
    goto single;
}
at_number:
    t = op & 4095;
single:
    n = (op >> 16) & 15;
    if (!(op & (1 << 23)))
        t = 0u - t;
    a = r[n];
    t += a;
    if (op & (1 << 24))
        a = t;
    v = r[SECOND] + (SECOND == 15 ? 4 : 0);
    if ((op & (1 << 24 | 1 << 21)) != 1 << 24 && (!(op & (1 << 20)) || n != SECOND))
        r[n] = t;
    if (op & (1 << 20)) {
        if (op & (1 << 22))
            v = load(g, a, 1, &left);
        else {
            v = load(g, a, 4, &left);
            if (a & 3)
                v = rotate(v, 8 * (a & 3));
        }
        goto loaded;
    }
    saved = op & (1 << 22) ? save(g, a, v, 1, left, ip) : save(g, a, v, 4, left, ip);
    goto stored;
block: {
    n = (op >> 16) & 15;
    unsigned list = op & 65535, count = count_of(list);
    bool in = op & (1 << 20), up = op & (1 << 23), pre = op & (1 << 24),
         listed = list >> n & 1, wb = (op & (1 << 21)) && (!in || !listed);
    uint32_t low = up ? r[n] : r[n] - count * 4, last = up ? r[n] + count * 4 : low;
    a = low + (pre == up ? 4 : 0);
    if (list && !(op & (1 << 22)) && (in || (list < 32768 && !(wb && listed))) &&
        run(g, a, list, count, in, ip, &left)) {
        if (wb)
            r[n] = last;
        if (!in || list < 32768)
            goto data;
        t = r[15];
        bus = true;
        goto jump;
    }
    before_call(g, ip, g->limit - left);
    multiple(g, r[n], n, list, in, up, pre, wb, op & (1 << 22));
    goto called;
}
branch:
    if (op & (1 << 24))
        r[14] = address(g, ip);
    to = ip + 4 + (int32_t)sign_ext(op & 0xffffff, 24) * 4;
    if (op == 0xeafffffe && !g->timers)
        goto still;
    if (to < ip && !(op & (1 << 24)) && !--g->loop.left) {
        left = round_trip(g, address(g, ip) - 4, next, left);
        if (g->loop.asleep) {
            ip -= 4;
            goto sleep;
        }
    }
    if ((uintptr_t)to - (uintptr_t)g->code < g->code_size && to != ip) {
        if (g->code == g->iwram && left > 28 && g->loop.left > 2) {
            if (op == 0x1afffffb && left > 40)
                left = arm_copy(g, to, left);
            if (op == 0x1afffff9 || op == 0x1afffff7)
                left = arm_pairs(g, to, left, op == 0x1afffff7);
        }
        if (g->code != g->iwram || !gba_mixes(op) || to == g->strange[GBA_ODD(to)])
            goto local;
        left -= next + g->jump;
        next = g->fetch[0];
        ip = to;
        if (left > 0) {
            mixed_t m = gba_mix(g, op, ip, left);
            left = m.left;
            ip = m.ip;
            goto dispatch;
        }
        goto over;
    }
    t = address(g, to);
    bus = false;
    goto far;
bad:
    gba_fail(g, GBA_UNSUPPORTED);
    goto plain;
service:
    before_call(g, ip, g->limit - left);
    gba_swi(g, (op >> 16) & 255);
    goto called;

extra: {
    unsigned m = op & 15;
    n = (op >> 16) & 15;
    if (!(op & 0x01900060)) {
        r[n] = r[m] * r[(op >> 8) & 15] + (op & (1 << 21) ? r[SECOND] : 0);
        left -= 2;
        goto plain;
    }
    if (op & 96) {
        t = op & (1 << 22) ? ((op >> 4) & 240) | m : r[m];
        if (!(op & (1 << 23)))
            t = 0u - t;
        t += r[n];
        a = op & (1 << 24) ? t : r[n];
        v = r[SECOND] + (SECOND == 15 ? 4 : 0);
        if ((op & (1 << 21) || !(op & (1 << 24))) && (!(op & (1 << 20)) || n != SECOND))
            r[n] = t;
        if (!(op & (1 << 20))) {
            saved = save(g, a, v, 2, left, ip);
            goto stored;
        }
        if ((op & 96) == 64 || ((op & 64) && (a & 1)))
            v = (uint32_t)(int8_t)load(g, a, 1, &left);
        else {
            v = load(g, a, 2, &left);
            if (op & 64)
                v = (uint32_t)(int16_t)v;
            else if (a & 1)
                v = rotate(v, 8);
        }
        goto loaded;
    }
    if (op & (1 << 24)) { /* SWP */
        bool byte = op & (1 << 22);
        before_call(g, ip, g->limit - left);
        a = r[n];
        v = byte ? gba_read(g, a, 1) : read_word(g, a);
        gba_write(g, a, r[m], byte ? 1 : 4);
        r[SECOND] = v;
        g->penalty += 2;
        goto called;
    }
    uint32_t s = r[(op >> 8) & 15];
    if (op & (1 << 23)) {
        uint64_t w = op & (1 << 22) ? (uint64_t)((int64_t)(int32_t)r[m] * (int32_t)s)
                                    : (uint64_t)r[m] * s;
        if (op & (1 << 21))
            w += ((uint64_t)r[n] << 32) | r[SECOND];
        r[n] = w >> 32;
        r[SECOND] = w;
        if (op & (1 << 20)) {
            c->neg = r[n];
            c->zero = (uint32_t)(w >> 32) | (uint32_t)w;
        }
    } else {
        r[n] = r[m] * s + (op & (1 << 21) ? r[SECOND] : 0);
        if (op & (1 << 20))
            nz(c, r[n]);
    }
    left -= 2;
    goto plain;
}
special: { /* MRS and MSR */
    unsigned id = bank(c->psr);
    n = (op >> 16) & 15;
    bool banked = op & (1 << 22);
    if (!(op & (1 << 21))) {
        r[SECOND] = banked && id ? c->spsr[id] : packed(c);
        goto plain;
    }
    uint32_t bits = op & (1 << 25) ? rotate(op & 255, (op >> 7) & 30) : operand(c, op).v;
    uint32_t mask = (n & 8 ? 0xf0000000u : 0) | (n & 1 ? 255u : 0);
    if (banked && id)
        c->spsr[id] = (c->spsr[id] & ~mask) | (bits & mask);
    else {
        if ((c->psr & 31) == 16)
            mask &= ~255u;
        if (mask & 255) {
            before_call(g, ip, g->limit - left);
            status(g, (packed(c) & ~mask) | (bits & mask));
            goto called;
        }
        if (mask)
            unpack(c, bits);
    }
    goto plain;
}
plain:
    ARM_NEXT(at_plain, 0);
at_plain:
    ip -= 4;
    c->data_bus = false;
    goto leave;
loaded:
    if (SECOND == 15) {
        t = v;
        bus = true;
        goto jump;
    }
    r[SECOND] = v;
data:
    ARM_NEXT(at_data, 1);
at_data:
    ip -= 4;
    c->data_bus = true;
leave:
    c->pc = address(g, ip);
    if (left <= 0)
        keep(g, ip);
    else if (ip == end)
        goto near;
stop:
    g->cycles = g->limit - left;
    if (left > 0 && !(c->psr & THUMB) && c->pc != 0x138)
        goto again;
    return;
near:
    ip = hop(g, c->pc);
    if (!ip)
        goto stop;
    end = g->end;
    next = g->fetch[c->data_bus];
    goto dispatch;
stored:
    left = saved.left;
    if (LIKELY(saved.same))
        goto data;
    left -= next;
    c->data_bus = true;
    c->pc = address(g, ip);
    goto stop;
called:
    left = g->limit - after_call(g, ip) - next;
    goto stop;
local:
    left -= next + g->jump;
    next = g->fetch[0];
#if GBA_JIT
    if ((uintptr_t)ip - (uintptr_t)to - 20u <= 80u && left > 12 && g->jit) {
        gba_chunk_t block = gba_jit_run(g, to, left, next, false);
        to = block.ip;
        left = block.left;
        next = block.next;
    }
#endif
    ip = to;
    if (left > 0)
        goto dispatch;
over:
    c->data_bus = false;
    c->pipe_pc = 0;
    c->pc = address(g, ip);
    goto stop;
sleep: /* In front of the jump that closes the round. */
    c->data_bus = next != g->fetch[0];
    c->pipe_pc = 0;
    c->pc = address(g, ip);
    goto stop;
still: /* Nothing but the next display event can end this. */
    left = g->limit - g->stop;
    c->data_bus = false;
    c->pipe_pc = 0;
    c->pc = address(g, to);
    goto stop;
jump:
    t &= ~3u;
    if (t - g->code_pc < g->code_size) {
        to = g->code + (t - g->code_pc);
        if (to != ip)
            goto local;
    }
far:
    c->pc = t & (c->psr & THUMB ? ~1u : ~3u);
    c->pipe_pc = 0;
    left -= next;
    if (c->pc != address(g, ip)) {
        left -= jump_cost(g);
        bus = false;
    }
    c->data_bus = bus;
    if (left > 0 && !(c->psr & THUMB) && c->pc != 0x138)
        goto near;
    goto stop;
}

/* The BIOS can save the same six registers on every scanline.
 * In IWRAM the six words take six cycles. On return
 * the ordinary reads would also link this page. Keep their effect on the
 * page table, including the general path for a stack crossing a page. */
static COMPACT void irq_stack(gba_t *g, bool load)
{
    uint32_t *r = g->cpu.r;
    unsigned a = r[13] - (load ? 0 : 24);
    if (UNLIKELY(a >> 24 != 3 || (a & 3) || (a & INSIDE) > GBA_PAGE - 24)) {
        multiple(g, r[13], 13, 0x500f, load, load, !load, true, false);
        return;
    }
    word_t *p = (word_t *)(g->iwram + (a & 32767));
    if (load) {
        gba_link(g, a, false);
        r[0] = p[0];
        r[1] = p[1];
        r[2] = p[2];
        r[3] = p[3];
        r[12] = p[4];
        r[14] = p[5];
        r[13] += 24;
    } else {
        p[0] = r[0];
        p[1] = r[1];
        p[2] = r[2];
        p[3] = r[3];
        p[4] = r[12];
        p[5] = r[14];
        r[13] = a;
    }
    g->cpu.data_bus = true;
    g->penalty += 6 + load;
}

/* BIOS IRQ prologue and epilogue, without a BIOS dump. */
void gba_irq(gba_t *g)
{
    gba_cpu_t *c = &g->cpu;
    g->latch = 0xe25ef004;
    c->spsr[2] = c->psr;
    status(g, (c->psr & ~63u) | 18 | DISABLE);
    c->r[14] = c->pc + 4;
    irq_stack(g, false);
    c->r[0] = 0x04000000;
    c->r[14] = 0x138;
    jump(c, rd32(g->iwram + 0x7ffc));
    g->penalty += 12;
    c->psr = packed(c);
}
/* Run until g->limit. A write, a call or a status that may let an interrupt or a
 * DMA in sets the limit to 0, which ends this after the current instruction. */
void gba_execute(gba_t *g)
{
    gba_cpu_t *c = &g->cpu;
    unpack(c, c->psr);
    while (g->cycles < g->limit && !g->error) {
        if (c->pc == 0x138 && (c->psr & 31) == 18) {
            g->penalty = 0;
            irq_stack(g, true);
            g->latch = 0xe55ec002;
            unsigned back = c->r[14] - 4;
            restore(g);
            jump(c, back);
            g->cycles += 15 + g->penalty;
        } else if (c->psr & THUMB)
            thumb(g);
        else
            arm(g);
    }
    c->psr = packed(c);
}
