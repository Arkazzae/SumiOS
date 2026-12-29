/* ARM7TDMI interpreter, based on the SolOS ARM and Thumb decoders.
 * pc is the next fetch, r15 the pipelined PC seen by the instruction. */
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
 * for a rotation, one bit through the carry. */
static uint32_t shift(uint32_t v, unsigned kind, unsigned n, bool immediate, uint32_t *carry)
{
    if (!n) {
        if (!immediate || !kind)
            return v;
        if (kind == 3) {
            unsigned in = *carry;
            *carry = v & 1;
            return v >> 1 | in << 31;
        }
        n = 32;
    }
    if (kind == 3) {
        v = rotate(v, n);
        *carry = v >> 31;
        return v;
    }
    if (n < 32) {
        *carry = (kind ? v >> (n - 1) : v >> (32 - n)) & 1;
        return !kind ? v << n : kind == 1 ? v >> n : (uint32_t)((int32_t)v >> n);
    }
    if (kind == 2) {
        *carry = v >> 31;
        return (uint32_t)((int32_t)v >> 31);
    }
    *carry = n > 32 ? 0 : kind ? v >> 31 : v & 1;
    return 0;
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
enum { ROUND_CLOCKS = 6000, WAIT_MOST = 256 };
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
static __attribute__((noinline)) unsigned round_trip(gba_t *g, uint32_t pc, unsigned next,
                                                     unsigned cycles)
{
    gba_loop_t *l = &g->loop;
    uint32_t psr = packed(&g->cpu);
    l->left = 1;
    if (l->watch) {
        if (pc != l->pc || psr != l->psr || next != l->next ||
            memcmp(l->r, g->cpu.r, sizeof l->r)) {
            if (cycles - l->cycles > ROUND_CLOCKS)
                gba_drop(g);
            return cycles;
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
            return cycles;
        }
        /* The first round may differ, by what lay on the stack. */
        if (cycles - l->first > ROUND_CLOCKS) {
            gba_drop(g);
            return cycles;
        }
    } else {
        l->first = cycles;
        memset(g->link[1], 0xff, sizeof g->link[1]);
    }
    memcpy(l->r, g->cpu.r, sizeof l->r);
    l->psr = psr;
    l->pc = pc;
    l->next = next;
    l->cycles = cycles;
    l->words = 0;
    l->looks = l->events = false;
    l->watch = true;
    return cycles;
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
static inline uint32_t load(gba_t *g, uint32_t a, unsigned w, unsigned *cycles)
{
    unsigned region = a >> 24, off = a & (32768 - w);
    if (region == 3) {
        const uint8_t *p = g->iwram + off;
        *cycles += 2;
        return w == 4 ? *(const word_t *)p : w == 2 ? *(const half_t *)p : *p;
    }
    const gba_link_t *l = &g->link[0][(a >> PAGE_BITS) & (GBA_LINKS - 1)];
    uint32_t v;
    if (l->tag == a >> PAGE_BITS) {
        const uint8_t *p = (const uint8_t *)(l->base + (a & (0u - w)));
        v = w == 4 ? *(const word_t *)p : w == 2 ? *(const half_t *)p : *p;
    } else {
        g->cycles = *cycles;
        v = gba_look(g, a, w);
    }
    *cycles += 1 + g->wait[0][w == 4][region & 15];
    return v;
}
static __attribute__((noinline)) bool save_near(gba_t *g, uint32_t a, uint32_t v, unsigned w,
                                                unsigned cycles, const uint8_t *ip, bool code)
{
    if (code) {
        keep(g, ip);
        gba_drop(g);
    }
    g->cycles = cycles;
    gba_store(g, a, v, w);
    return !code;
}
/* False when the program has overwritten what it has already fetched. */
static inline bool save(gba_t *g, uint32_t a, uint32_t v, unsigned w, unsigned *cycles,
                        const uint8_t *ip)
{
    unsigned region = a >> 24, off = a & (32768 - w);
    if (region == 3) {
        uint8_t *p = g->iwram + off;
        bool code = overwrites(p, ip);
        *cycles += 1;
        if (code || g->loop.watch)
            return save_near(g, a, v, w, *cycles - 1, ip, code);
        if (w == 4)
            *(word_t *)p = v;
        else if (w == 2)
            *(half_t *)p = v;
        else
            *p = v;
        return true;
    }
    unsigned clocks = g->wait[0][w == 4][region & 15];
    const gba_link_t *l = &g->link[1][(a >> PAGE_BITS) & (GBA_LINKS - 1)];
    if (l->tag == a >> PAGE_BITS && (w > 1 || region == 2)) {
        uint8_t *p = (uint8_t *)(l->base + (a & (0u - w)));
        if (w == 4)
            *(word_t *)p = v;
        else if (w == 2)
            *(half_t *)p = v;
        else
            *p = v;
    } else {
        g->cycles = *cycles;
        gba_store(g, a, v, w);
    }
    *cycles += clocks;
    return true;
}
static unsigned count_of(unsigned list)
{
    unsigned n = 0;
    for (; list; list &= list - 1)
        n++;
    return n;
}
/* The plain cases of LDM and STM. False leaves the general way to do it all. */
static bool run(gba_t *g, uint32_t a, unsigned list, unsigned count, bool load,
                const uint8_t *ip, unsigned *cycles)
{
    uint32_t *r = g->cpu.r;
    unsigned first = g->wait[0][1][(a >> 24) & 15];
    uint8_t *p = run_of(g, a, count * 4, !load && !g->loop.watch);
    if (!p || (!load && p < ip + 8 && p + count * 4 > ip))
        return false;
    if (!load && g->loop.watch) {
        *cycles += count * first;
        for (; list; list >>= 1, r++)
            if (list & 1) {
                gba_store(g, a, *r, 4);
                a += 4;
            }
        return true;
    }
    word_t *w = (word_t *)p;
    if (load) {
        *cycles += 1 + first + (count - 1) * g->wait[1][1][(a >> 24) & 15];
        for (; list; list >>= 1, r++)
            if (list & 1)
                *r = *w++;
    } else {
        *cycles += count * first;
        for (; list; list >>= 1, r++)
            if (list & 1)
                *w++ = *r;
    }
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
static unsigned after_call(gba_t *g, const uint8_t *ip, unsigned cycles)
{
    cycles += g->penalty;
    if (g->cpu.pc != address(g, ip)) {
        cycles += jump_cost(g);
        g->cpu.data_bus = false;
    }
    return cycles;
}

static __attribute__((noinline)) void thumb(gba_t *g)
{
    gba_cpu_t *c = &g->cpu;
    uint32_t *r = c->r, a, v, t;
    const uint8_t *ip, *end, *to;
    unsigned cycles = g->cycles, next, op, d;
    bool bus;
again:
    if (!enter(g))
        return;
    ip = g->ip;
    end = g->end;
    next = g->fetch[c->data_bus];
dispatch:
    op = *(const half_t *)ip;
    ip += 2;
    d = op & 7;
    switch (op >> 8) {
    case 0x00 ... 0x07: {
        unsigned n = op >> 6;
        v = r[(op >> 3) & 7];
        if (n) {
            c->carry = (v >> (32 - n)) & 1;
            v <<= n;
        }
        goto result;
    }
    case 0x08 ... 0x0f: {
        unsigned n = ((op >> 6) - 1) & 31;
        v = r[(op >> 3) & 7] >> n;
        c->carry = v & 1;
        v >>= 1;
        goto result;
    }
    case 0x10 ... 0x17: {
        unsigned n = ((op >> 6) - 1) & 31;
        v = (uint32_t)((int32_t)r[(op >> 3) & 7] >> n);
        c->carry = v & 1;
        v = (uint32_t)((int32_t)v >> 1);
        goto result;
    }
    case 0x18 ... 0x19:
        r[d] = plus(c, r[(op >> 3) & 7], r[(op >> 6) & 7]);
        goto plain;
    case 0x1a ... 0x1b:
        r[d] = minus(c, r[(op >> 3) & 7], r[(op >> 6) & 7]);
        goto plain;
    case 0x1c ... 0x1d:
        r[d] = plus(c, r[(op >> 3) & 7], (op >> 6) & 7);
        goto plain;
    case 0x1e ... 0x1f:
        r[d] = minus(c, r[(op >> 3) & 7], (op >> 6) & 7);
        goto plain;
    case 0x20 ... 0x27:
        d = (op >> 8) & 7;
        v = op & 255;
        goto result;
    case 0x28 ... 0x2f:
        minus(c, r[(op >> 8) & 7], op & 255);
        goto plain;
    case 0x30 ... 0x37:
        d = (op >> 8) & 7;
        r[d] = plus(c, r[d], op & 255);
        goto plain;
    case 0x38 ... 0x3f:
        d = (op >> 8) & 7;
        r[d] = minus(c, r[d], op & 255);
        goto plain;
    case 0x40 ... 0x43: {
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
        case 7:
            v = shift(v, k == 7 ? 3 : k - 2, b & 255, false, &c->carry);
            break;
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
            goto plain;
        case 11:
            plus(c, v, b);
            goto plain;
        case 12:
            v |= b;
            break;
        case 13:
            v *= b;
            cycles++;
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
    case 0x44 ... 0x47: {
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
    case 0x48 ... 0x4f:
        d = (op >> 8) & 7;
        a = ((address(g, ip) + 2) & ~3u) + (op & 255) * 4;
        t = a - g->code_pc;
        if (t < g->code_size) {
            r[d] = *(const word_t *)(g->code + t);
            cycles += 1 + g->wait[0][1][(a >> 24) & 15];
            goto data;
        }
        goto load_word;
    case 0x50 ... 0x51:
        a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
        goto store_word;
    case 0x52 ... 0x53:
        a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
        goto store_half;
    case 0x54 ... 0x55:
        a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
        goto store_byte;
    case 0x56 ... 0x57:
        a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
        r[d] = (uint32_t)(int8_t)load(g, a, 1, &cycles);
        goto data;
    case 0x58 ... 0x59:
        a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
        goto load_word;
    case 0x5a ... 0x5b:
        a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
        goto load_half;
    case 0x5c ... 0x5d:
        a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
        goto load_byte;
    case 0x5e ... 0x5f:
        a = r[(op >> 3) & 7] + r[(op >> 6) & 7];
        r[d] = a & 1 ? (uint32_t)(int8_t)load(g, a, 1, &cycles)
                     : (uint32_t)(int16_t)load(g, a, 2, &cycles);
        goto data;
    case 0x60 ... 0x67:
        a = r[(op >> 3) & 7] + ((op >> 4) & 124);
        goto store_word;
    case 0x68 ... 0x6f:
        a = r[(op >> 3) & 7] + ((op >> 4) & 124);
        goto load_word;
    case 0x70 ... 0x77:
        a = r[(op >> 3) & 7] + ((op >> 6) & 31);
        goto store_byte;
    case 0x78 ... 0x7f:
        a = r[(op >> 3) & 7] + ((op >> 6) & 31);
        goto load_byte;
    case 0x80 ... 0x87:
        a = r[(op >> 3) & 7] + ((op >> 5) & 62);
        goto store_half;
    case 0x88 ... 0x8f:
        a = r[(op >> 3) & 7] + ((op >> 5) & 62);
        goto load_half;
    case 0x90 ... 0x97:
        d = (op >> 8) & 7;
        a = r[13] + (op & 255) * 4;
        goto store_word;
    case 0x98 ... 0x9f:
        d = (op >> 8) & 7;
        a = r[13] + (op & 255) * 4;
        goto load_word;
    case 0xa0 ... 0xa7:
        r[(op >> 8) & 7] = ((address(g, ip) + 2) & ~3u) + (op & 255) * 4;
        goto plain;
    case 0xa8 ... 0xaf:
        r[(op >> 8) & 7] = r[13] + (op & 255) * 4;
        goto plain;
    case 0xb0:
        r[13] += op & 128 ? 0u - (op & 127) * 4 : (op & 127) * 4;
        goto plain;
    case 0xb4 ... 0xb5: {
        unsigned list = (op & 255) | (op & 256) << 6, count = count_of(list);
        a = r[13] - count * 4;
        if (list && run(g, a, list, count, false, ip, &cycles)) {
            r[13] = a;
            goto data;
        }
        before_call(g, ip, cycles);
        multiple(g, r[13], 13, list, false, false, true, true, false);
        goto called;
    }
    case 0xbc ... 0xbd: {
        unsigned list = (op & 255) | (op & 256) << 7, count = count_of(list);
        a = r[13];
        if (list && run(g, a, list, count, true, ip, &cycles)) {
            r[13] = a + count * 4;
            if (!(op & 256))
                goto data;
            t = r[15];
            bus = true;
            goto jump;
        }
        before_call(g, ip, cycles);
        multiple(g, a, 13, list, true, true, false, true, false);
        goto called;
    }
    case 0xc0 ... 0xcf: {
        unsigned list = op & 255, count = count_of(list), base = (op >> 8) & 7;
        bool in = op & 2048, listed = list >> base & 1;
        a = r[base];
        if (list && (in || !listed) && run(g, a, list, count, in, ip, &cycles)) {
            if (!listed)
                r[base] = a + count * 4;
            goto data;
        }
        before_call(g, ip, cycles);
        multiple(g, a, base, list, in, true, false, !in || !listed, false);
        goto called;
    }
    case 0xd0:
        if (!c->zero)
            goto branch;
        goto plain;
    case 0xd1:
        if (c->zero)
            goto branch;
        goto plain;
    case 0xd2:
        if (c->carry)
            goto branch;
        goto plain;
    case 0xd3:
        if (!c->carry)
            goto branch;
        goto plain;
    case 0xda:
        if ((int32_t)(c->neg ^ c->over) >= 0)
            goto branch;
        goto plain;
    case 0xdb:
        if ((int32_t)(c->neg ^ c->over) < 0)
            goto branch;
        goto plain;
    case 0xd4 ... 0xd9:
    case 0xdc ... 0xde:
        if (cond(c, (op >> 8) & 15))
            goto branch;
        goto plain;
    case 0xdf:
        before_call(g, ip, cycles);
        gba_swi(g, op & 255);
        goto called;
    case 0xe0 ... 0xe7:
        to = ip + 2 + (int32_t)sign_ext(op & 2047, 11) * 2;
        if (op == 0xe7fe && !g->timers)
            goto still;
        goto taken;
    case 0xf0 ... 0xf7:
        r[14] = address(g, ip) + 2 + (sign_ext(op & 2047, 11) << 12);
        goto plain;
    case 0xf8 ... 0xff:
        t = r[14] + (op & 2047) * 2;
        r[14] = address(g, ip) | 1;
        bus = false;
        goto jump;
    default:
        gba_fail(g, GBA_UNSUPPORTED);
        goto plain;
    }
result:
    r[d] = v;
    nz(c, v);
plain:
    cycles += next;
    next = g->fetch[0];
    if (cycles < g->limit && ip != end)
        goto dispatch;
    c->data_bus = false;
    goto leave;

load_word:
    v = load(g, a, 4, &cycles);
    if (a & 3)
        v = rotate(v, 8 * (a & 3));
    r[d] = v;
    goto data;
load_half:
    v = load(g, a, 2, &cycles);
    if (a & 1)
        v = rotate(v, 8);
    r[d] = v;
    goto data;
load_byte:
    r[d] = load(g, a, 1, &cycles);
    goto data;
store_word:
    if (save(g, a, r[d], 4, &cycles, ip))
        goto data;
    goto overwritten;
store_half:
    if (save(g, a, r[d], 2, &cycles, ip))
        goto data;
    goto overwritten;
store_byte:
    if (save(g, a, r[d], 1, &cycles, ip))
        goto data;
overwritten:
    cycles += next;
    c->data_bus = true;
    c->pc = address(g, ip);
    goto left;
data:
    cycles += next;
    next = g->fetch[1];
    if (cycles < g->limit && ip != end)
        goto dispatch;
    c->data_bus = true;
leave:
    c->pc = address(g, ip);
    if (cycles >= g->limit)
        keep(g, ip);
left:
    g->cycles = cycles;
    if (cycles < g->limit && (c->psr & THUMB))
        goto again;
    return;
called:
    cycles = after_call(g, ip, cycles) + next;
    goto left;

branch:
    to = ip + 2 + (int8_t)op * 2;
taken:
    if (to < ip && !--g->loop.left) {
        cycles = round_trip(g, address(g, ip) - 2, next, cycles);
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
local:
    cycles += next + g->jump;
    ip = to;
    next = g->fetch[0];
    if (cycles < g->limit)
        goto dispatch;
    c->data_bus = false;
    c->pipe_pc = 0;
    c->pc = address(g, ip);
    goto left;
sleep: /* In front of the jump that closes the round. */
    c->data_bus = next != g->fetch[0];
    c->pipe_pc = 0;
    c->pc = address(g, ip);
    goto left;
still: /* Nothing but the next display event can end this. */
    cycles = g->stop;
    c->data_bus = false;
    c->pipe_pc = 0;
    c->pc = address(g, to);
    goto left;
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
    cycles += next;
    if (c->pc != address(g, ip)) {
        cycles += jump_cost(g);
        bus = false;
    }
    c->data_bus = bus;
    goto left;
}

static uint32_t operand(gba_cpu_t *c, uint32_t op, uint32_t *carry)
{
    if (op & (1 << 25)) {
        unsigned n = (op >> 7) & 30;
        uint32_t v = rotate(op & 255, n);
        if (n)
            *carry = v >> 31;
        return v;
    }
    unsigned m = op & 15;
    uint32_t v = c->r[m];
    if (!(op & 0xff0))
        return v;
    if (!(op & 16))
        return shift(v, (op >> 5) & 3, (op >> 7) & 31, true, carry);
    return shift(v + (m == 15 ? 4 : 0), (op >> 5) & 3, c->r[(op >> 8) & 15] & 255, false, carry);
}
static __attribute__((noinline)) void arm(gba_t *g)
{
    gba_cpu_t *c = &g->cpu;
    uint32_t *r = c->r, op, a, v, t;
    const uint8_t *ip, *end, *to;
    unsigned cycles = g->cycles, next, n, d;
    bool bus;
again:
    if (!enter(g))
        return;
    ip = g->ip;
    end = g->end;
    next = g->fetch[c->data_bus];
dispatch:
    op = *(const word_t *)ip;
    ip += 4;
    if (op >> 28 != 14 && !cond(c, op >> 28))
        goto plain;
    n = (op >> 16) & 15;
    d = (op >> 12) & 15;
    r[15] = address(g, ip) + 4;
    switch ((op >> 25) & 7) {
    case 0:
        if ((op & 0x90) == 0x90)
            goto extra;
        if ((op & 0x0ffffff0) == 0x012fff10) {
            t = r[op & 15];
            bus = false;
            if (t & 1)
                c->psr |= THUMB;
            goto far;
        }
        /* fall through */
    case 1: {
        unsigned k = (op >> 21) & 15;
        bool set = op & (1 << 20);
        uint32_t carry = c->carry, b;
        if (!set && k >= 8 && k < 12)
            goto special;
        a = r[n];
        if (n == 15 && (op & 0x2000010) == 16)
            a += 4;
        b = operand(c, op, &carry);
        switch (k) {
        case 0:
        case 8:
            v = a & b;
            break;
        case 1:
        case 9:
            v = a ^ b;
            break;
        case 2:
        case 10:
            v = set ? minus(c, a, b) : a - b;
            goto counted;
        case 3:
            v = set ? minus(c, b, a) : b - a;
            goto counted;
        case 4:
        case 11:
            v = set ? plus(c, a, b) : a + b;
            goto counted;
        case 5:
            v = with_carry(c, a, b, set);
            goto counted;
        case 6:
            v = with_carry(c, a, ~b, set);
            goto counted;
        case 7:
            v = with_carry(c, b, ~a, set);
            goto counted;
        case 12:
            v = a | b;
            break;
        case 13:
            v = b;
            break;
        case 14:
            v = a & ~b;
            break;
        default:
            v = ~b;
            break;
        }
        if (set) {
            c->carry = carry;
            nz(c, v);
        }
    counted:
        if (d != 15) {
            if (k < 8 || k > 11)
                r[d] = v;
            goto plain;
        }
        if (set) {
            before_call(g, ip, cycles);
            restore(g);
        }
        t = v;
        bus = false;
        if (k < 8 || k > 11)
            goto far;
        if (set)
            goto called;
        goto plain;
    }
    case 2:
        t = op & 4095;
        goto single;
    case 3: {
        uint32_t carry = c->carry;
        t = r[op & 15];
        if (op & 0xff0)
            t = shift(t, (op >> 5) & 3, (op >> 7) & 31, true, &carry);
    }
    single:
        if (!(op & (1 << 23)))
            t = 0u - t;
        t += r[n];
        a = op & (1 << 24) ? t : r[n];
        v = r[d] + (d == 15 ? 4 : 0);
        if ((op & (1 << 21) || !(op & (1 << 24))) && (!(op & (1 << 20)) || n != d))
            r[n] = t;
        if (op & (1 << 20)) {
            if (op & (1 << 22))
                v = load(g, a, 1, &cycles);
            else {
                v = load(g, a, 4, &cycles);
                if (a & 3)
                    v = rotate(v, 8 * (a & 3));
            }
            goto loaded;
        }
        if (op & (1 << 22) ? save(g, a, v, 1, &cycles, ip) : save(g, a, v, 4, &cycles, ip))
            goto data;
        goto overwritten;
    case 4: {
        unsigned list = op & 65535, count = count_of(list);
        bool in = op & (1 << 20), up = op & (1 << 23), pre = op & (1 << 24),
             listed = list >> n & 1, wb = (op & (1 << 21)) && (!in || !listed);
        uint32_t low = up ? r[n] : r[n] - count * 4, last = up ? r[n] + count * 4 : low;
        a = low + (pre == up ? 4 : 0);
        if (list && !(op & (1 << 22)) && (in || (list < 32768 && !(wb && listed))) &&
            run(g, a, list, count, in, ip, &cycles)) {
            if (wb)
                r[n] = last;
            if (!in || list < 32768)
                goto data;
            t = r[15];
            bus = true;
            goto jump;
        }
        before_call(g, ip, cycles);
        multiple(g, r[n], n, list, in, up, pre, wb, op & (1 << 22));
        goto called;
    }
    case 5:
        if (op & (1 << 24))
            r[14] = address(g, ip);
        to = ip + 4 + (int32_t)sign_ext(op & 0xffffff, 24) * 4;
        if (op == 0xeafffffe && !g->timers)
            goto still;
        if (to < ip && !(op & (1 << 24)) && !--g->loop.left) {
            cycles = round_trip(g, address(g, ip) - 4, next, cycles);
            if (g->loop.asleep) {
                ip -= 4;
                goto sleep;
            }
        }
        if ((uintptr_t)to - (uintptr_t)g->code < g->code_size && to != ip)
            goto local;
        t = address(g, to);
        bus = false;
        goto far;
    default:
        if ((op >> 24 & 15) != 15) {
            gba_fail(g, GBA_UNSUPPORTED);
            goto plain;
        }
        before_call(g, ip, cycles);
        gba_swi(g, (op >> 16) & 255);
        goto called;
    }

extra: {
    unsigned m = op & 15;
    if (op & 96) {
        t = op & (1 << 22) ? ((op >> 4) & 240) | m : r[m];
        if (!(op & (1 << 23)))
            t = 0u - t;
        t += r[n];
        a = op & (1 << 24) ? t : r[n];
        v = r[d] + (d == 15 ? 4 : 0);
        if ((op & (1 << 21) || !(op & (1 << 24))) && (!(op & (1 << 20)) || n != d))
            r[n] = t;
        if (!(op & (1 << 20))) {
            if (save(g, a, v, 2, &cycles, ip))
                goto data;
            goto overwritten;
        }
        if ((op & 96) == 64 || ((op & 64) && (a & 1)))
            v = (uint32_t)(int8_t)load(g, a, 1, &cycles);
        else {
            v = load(g, a, 2, &cycles);
            if (op & 64)
                v = (uint32_t)(int16_t)v;
            else if (a & 1)
                v = rotate(v, 8);
        }
        goto loaded;
    }
    if (op & (1 << 24)) { /* SWP */
        bool byte = op & (1 << 22);
        before_call(g, ip, cycles);
        a = r[n];
        v = byte ? gba_read(g, a, 1) : read_word(g, a);
        gba_write(g, a, r[m], byte ? 1 : 4);
        r[d] = v;
        g->penalty += 2;
        goto called;
    }
    uint32_t s = r[(op >> 8) & 15];
    if (op & (1 << 23)) {
        uint64_t w = op & (1 << 22) ? (uint64_t)((int64_t)(int32_t)r[m] * (int32_t)s)
                                    : (uint64_t)r[m] * s;
        if (op & (1 << 21))
            w += ((uint64_t)r[n] << 32) | r[d];
        r[n] = w >> 32;
        r[d] = w;
        if (op & (1 << 20)) {
            c->neg = r[n];
            c->zero = (uint32_t)(w >> 32) | (uint32_t)w;
        }
    } else {
        r[n] = r[m] * s + (op & (1 << 21) ? r[d] : 0);
        if (op & (1 << 20))
            nz(c, r[n]);
    }
    cycles += 2;
    goto plain;
}
special: { /* MRS and MSR */
    unsigned id = bank(c->psr);
    bool saved = op & (1 << 22);
    if (!(op & (1 << 21))) {
        r[d] = saved && id ? c->spsr[id] : packed(c);
        goto plain;
    }
    uint32_t carry = c->carry, bits = operand(c, op, &carry);
    uint32_t mask = (n & 8 ? 0xf0000000u : 0) | (n & 1 ? 255u : 0);
    if (saved && id)
        c->spsr[id] = (c->spsr[id] & ~mask) | (bits & mask);
    else {
        if ((c->psr & 31) == 16)
            mask &= ~255u;
        if (mask & 255) {
            before_call(g, ip, cycles);
            status(g, (packed(c) & ~mask) | (bits & mask));
            goto called;
        }
        if (mask)
            unpack(c, bits);
    }
    goto plain;
}
plain:
    cycles += next;
    next = g->fetch[0];
    if (cycles < g->limit && ip != end)
        goto dispatch;
    c->data_bus = false;
    goto leave;
loaded:
    if (d == 15) {
        t = v;
        bus = true;
        goto jump;
    }
    r[d] = v;
data:
    cycles += next;
    next = g->fetch[1];
    if (cycles < g->limit && ip != end)
        goto dispatch;
    c->data_bus = true;
leave:
    c->pc = address(g, ip);
    if (cycles >= g->limit)
        keep(g, ip);
left:
    g->cycles = cycles;
    if (cycles < g->limit && !(c->psr & THUMB))
        goto again;
    return;
overwritten:
    cycles += next;
    c->data_bus = true;
    c->pc = address(g, ip);
    goto left;
called:
    cycles = after_call(g, ip, cycles) + next;
    goto left;
local:
    cycles += next + g->jump;
    ip = to;
    next = g->fetch[0];
    if (cycles < g->limit)
        goto dispatch;
    c->data_bus = false;
    c->pipe_pc = 0;
    c->pc = address(g, ip);
    goto left;
sleep: /* In front of the jump that closes the round. */
    c->data_bus = next != g->fetch[0];
    c->pipe_pc = 0;
    c->pc = address(g, ip);
    goto left;
still: /* Nothing but the next display event can end this. */
    cycles = g->stop;
    c->data_bus = false;
    c->pipe_pc = 0;
    c->pc = address(g, to);
    goto left;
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
    cycles += next;
    if (c->pc != address(g, ip)) {
        cycles += jump_cost(g);
        bus = false;
    }
    c->data_bus = bus;
    goto left;
}

/* BIOS IRQ prologue and epilogue, without a BIOS dump. */
void gba_irq(gba_t *g)
{
    gba_cpu_t *c = &g->cpu;
    g->latch = 0xe25ef004;
    c->spsr[2] = c->psr;
    status(g, (c->psr & ~63u) | 18 | DISABLE);
    c->r[14] = c->pc + 4;
    multiple(g, c->r[13], 13, 0x500f, false, false, true, true, false);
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
            multiple(g, c->r[13], 13, 0x500f, true, true, false, true, false);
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
