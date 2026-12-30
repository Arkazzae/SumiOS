/* A bounded ARM7TDMI -> Xtensa LX7 basic block compiler for the S3.
 * Only straight-line code. All control transfers, I/O and event boundaries
 * stay in cpu.c. A block never calls out or branches on a guest value. */
#include "internal.h"
#if GBA_JIT

enum { OPS = 24, REFS = 6, SITES = 512, HOT = 32, MAX_CODE = 480 };
typedef struct {
    uint8_t base, width;
    int16_t offset;
} ref_t;
enum { WRITE = 8 };
typedef struct {
    uint32_t pc;
    uint8_t count, extra, refs, last_data;
    /* Followed by refs memory descriptors, a copy of the source and,
     * at the next word boundary, the Xtensa function. */
} block_t;
typedef struct gba_jit {
    unsigned used, size;
    uint32_t translated[2];
    uint16_t at[SITES];
    uint8_t heat[SITES];
    uint8_t data[];
} jit_t;

#ifdef GBA_IRAM
/* The linker groups the CPU's constants, literal pool and code. Calls
 * use literal addresses. Preserve relative branches and L32R offsets by
 * moving the pool and instructions together. The jump tables reference
 * labels within the same unit. Keep data on the byte-addressable bus. */
extern const uint32_t __app_iram_data[], __app_iram_data_end[], __app_iram_start[], instructions[], __app_iram_end[];
static size_t resident(gba_t *g, size_t room)
{
    uintptr_t data = (uintptr_t)__app_iram_data, text = (uintptr_t)__app_iram_start;
    unsigned constants = (uintptr_t)__app_iram_data_end - data;
    unsigned length = (uintptr_t)__app_iram_end - text;
    unsigned pool = (uintptr_t)instructions - text;
    unsigned entry = (uintptr_t)gba_frame_body - text;
    if (entry >= length || pool >= length || ((constants | length | pool) & 3) ||
        length > 40960 || constants > 8192 ||
        room < sizeof *g + 4 + 112 * GBA_PAGE + constants + length)
        return room;
    size_t off = room - constants - length;
    uint32_t *dst = (uint32_t *)((uint8_t *)g + off);
    uintptr_t code = (uintptr_t)dst + constants + 0x6f0000u;
    memcpy(dst, __app_iram_data, constants);
    memcpy(dst + constants / 4, (const void *)(text - 0x6000000u), length);
    for (unsigned i = 0; i < (constants + pool) / 4; i++) {
        uint32_t v = dst[i];
        if (v - text < length)
            dst[i] = code + (v - text);
        else if (v - data < constants)
            dst[i] = (uintptr_t)dst + (v - data);
    }
    volatile uint32_t *target = (volatile uint32_t *)code;
    for (unsigned i = 0; i < length / 4; i++)
        target[i] = dst[constants / 4 + i];
    __asm__ volatile ("memw; isync" ::: "memory");
    g->resident_frame = (gba_result_t (*)(gba_t *, unsigned, gba_line_t))(code + entry);
    return off;
}
#endif

size_t gba_jit_init(gba_t *g, size_t bytes)
{
    size_t space = 6144;
    if (bytes < sizeof *g + 4 + 96 * GBA_PAGE + space)
        return bytes;
    size_t at = (bytes - space) & ~(size_t)3;
    uintptr_t base = (uintptr_t)g + at;
#if defined(__XTENSA__)
    /* The two addresses of S3 internal SRAM, as in targets/s3/flash_speed.c. */
    if ((uintptr_t)g < 0x3fc88000u || base < (uintptr_t)g || base > 0x3fcf0000u - space)
        return bytes;
#endif
    jit_t *j = (jit_t *)base;
    memset(j, 0, sizeof *j);
    j->used = 4;
    j->size = space - sizeof *j;
    g->jit = j;
#ifdef GBA_IRAM
    return resident(g, at);
#else
    return at;
#endif
}

/* r15 and conditionally executed instructions are dispatch boundaries.
 * For a word transfer the base must be an input register, possibly adjusted
 * by an earlier add/sub immediate. No guest address reaches native code. */
enum operation { AND, XOR, SUB, RSB, ADD, OR, MOV, BIC, NOT, MUL, LOAD, STORE };
enum { NZ = 1, C = 2, V = 4, ALL = NZ | C | V, NONE = 15 };
typedef struct {
    uint8_t kind, dst, a, b, flags, shift, by, width;
    int16_t value;
} op_t;
static bool thumb_op(op_t *u, unsigned op)
{
    unsigned d = op & 7, s = op >> 3 & 7, k = op >> 6 & 15;
    *u = (op_t){.dst = d, .a = d, .b = s, .flags = NZ};
    if (op < 0x1800) {
        u->kind = MOV;
        u->shift = op >> 11;
        u->by = op >> 6 & 31;
        if (u->shift && !u->by)
            u->by = 32;
        if (u->by)
            u->flags |= C;
    } else if (op < 0x2000) {
        u->kind = op & 512 ? SUB : ADD;
        u->a = s;
        u->b = op & 1024 ? NONE : k & 7;
        u->value = k & 7;
        u->flags = ALL;
    } else if (op < 0x4000) {
        k = op >> 11 & 3;
        u->a = op >> 8 & 7;
        u->dst = k == 1 ? NONE : u->a;
        u->b = NONE;
        u->value = op & 255;
        u->kind = !k ? MOV : k == 2 ? ADD : SUB;
        u->flags = k ? ALL : NZ;
    } else if (op < 0x4400) {
        switch (k) {
        case 8: u->dst = NONE; /* fall through */
        case 0: u->kind = AND; break;
        case 1: u->kind = XOR; break;
        case 9:
            u->a = s;
            u->b = NONE;
            u->kind = RSB;
            u->flags = ALL;
            break;
        case 10:
        case 11:
            u->dst = NONE;
            u->kind = k == 10 ? SUB : ADD;
            u->flags = ALL;
            break;
        case 12: u->kind = OR; break;
        case 13: u->kind = MUL; break;
        case 14: u->kind = BIC; break;
        case 15: u->kind = NOT; break;
        default: return false;
        }
    } else if (op < 0x4700) {
        u->a = d | (op >> 4 & 8);
        u->b = op >> 3 & 15;
        if (u->a == 15 || u->b == 15)
            return false;
        k = op >> 8 & 3;
        u->dst = k == 1 ? NONE : u->a;
        u->kind = !k ? ADD : k == 1 ? SUB : MOV;
        u->flags = k == 1 ? ALL : 0;
    } else if (op >= 0x6000 && op < 0xa000) {
        bool sp = op >= 0x9000;
        u->kind = op & 2048 ? LOAD : STORE;
        u->a = sp ? 13 : s;
        u->b = sp ? op >> 8 & 7 : d;
        u->dst = u->kind == LOAD ? u->b : NONE;
        u->width = sp || op < 0x7000 ? 4 : op < 0x8000 ? 1 : 2;
        u->value = (sp ? op & 255 : op >> 6 & 31) * u->width;
        u->flags = 0;
    } else
        return false;
    return true;
}
static bool arm_op(op_t *u, uint32_t op)
{
    unsigned a = op >> 16 & 15, d = op >> 12 & 15, b = op & 15;
    *u = (op_t){.dst = d, .a = a, .b = b};
    if ((op & 0xfff0f0f0) == 0xe0000090) {
        u->kind = MUL;
        u->dst = a;
        u->a = op >> 8 & 15;
        return a != 15 && b != 15 && u->a != 15;
    }
    if ((op & 0xff200000) == 0xe5000000 && a != 15 && d != 15) {
        u->kind = op & (1 << 20) ? LOAD : STORE;
        u->b = d;
        u->dst = u->kind == LOAD ? d : NONE;
        u->width = op & (1 << 22) ? 1 : 4;
        u->value = (int)(op & 4095) * (op & (1 << 23) ? 1 : -1);
        return true;
    }
    if (op >> 26 != 0x38 || a == 15 || d == 15)
        return false;
    bool flags = op & (1 << 20);
    unsigned kind = op >> 21 & 15;
    if (kind >= 8 && kind <= 11) {
        if (!flags || d)
            return false;
        u->dst = NONE;
        kind -= 8;
        if (kind == 3)
            kind = 4;
    }
    if (kind >= 5 && kind <= 11)
        return false;
    u->kind = kind >= 12 ? kind - 7 : kind;
    if (flags)
        u->flags = kind >= 2 && kind <= 4 ? ALL : NZ;
    if (op & (1u << 25)) {
        uint32_t imm = rotate(op & 255, (op >> 7) & 30);
        if (imm > 2047 || (u->flags == NZ && (op & 0xf00)))
            return false;
        u->b = NONE;
        u->value = imm;
    } else {
        if (b == 15 || (op & 16))
            return false;
        u->shift = op >> 5 & 3;
        u->by = op >> 7 & 31;
        if (u->shift == 3 && !u->by)
            return false;
        if (u->shift && !u->by)
            u->by = 32;
        if (u->by && u->flags == NZ)
            u->flags |= C;
    }
    return true;
}

/* Windowed ABI. a0/a1 belong to the call, a2 is the CPU, a3 the array
 * of checked memory pointers. a4-a7 are scratch, a8-a15 cache r0-r7.
 * Fixed 24-bit encodings except for the final RETW.N. */
typedef struct {
    uint8_t *code;
    unsigned n, known, dirty;
} emitter_t;
static void emit(emitter_t *e, unsigned word)
{
    if (e->n + 3 <= MAX_CODE) {
        uint8_t *p = e->code + e->n;
        p[0] = word;
        p[1] = word >> 8;
        p[2] = word >> 16;
    }
    e->n += 3;
}
static void alu(emitter_t *e, unsigned code, unsigned dst, unsigned a, unsigned b)
{
    emit(e, code | dst << 12 | a << 8 | b << 4);
}
static void literal(emitter_t *e, unsigned dst, unsigned value)
{
    emit(e, 0xa002 | dst << 4 | (value & 0xf00) | (value & 255) << 16);
}
static void set(emitter_t *e, unsigned slot, unsigned reg)
{
    emit(e, 0x6202 | reg << 4 | slot << 16);
}
static unsigned get(emitter_t *e, unsigned slot, unsigned temp)
{
    unsigned reg = slot < 8 ? slot + 8 : temp;
    if (!(e->known & (1u << slot))) {
        emit(e, 0x2202 | reg << 4 | slot << 16);
        if (slot < 8)
            e->known |= 1u << slot;
    }
    return reg;
}
static void bit(emitter_t *e, unsigned reg, unsigned index)
{
    alu(e, 0x040000 | (index >> 4) << 16, 7, index & 15, reg);
    set(e, offsetof(gba_cpu_t, carry) / 4, 7);
}
static unsigned operand(emitter_t *e, const op_t *u)
{
    if (u->b == NONE) {
        literal(e, 5, u->value);
        return 5;
    }
    unsigned r = get(e, u->b, 5), n = u->by;
    if (!n)
        return r;
    if ((u->flags & C) && !(u->kind >= SUB && u->kind <= ADD))
        bit(e, r, u->shift ? n - 1 : 32 - n);
    if (!u->shift) {
        n = 32 - n;
        alu(e, 0x010000 | (n >> 4) << 20, 5, r, n & 15);
    } else if (u->shift == 1) {
        if (n == 32)
            literal(e, 5, 0);
        else if (n < 16)
            alu(e, 0x410000, 5, n, r);
        else
            alu(e, 0x050000 | (31 - n) << 20, 5, n & 15, r);
    } else if (u->shift == 3) {
        emit(e, 0x404000 | (n & 15) << 8 | (n & 16)); /* SSAI */
        alu(e, 0x810000, 5, r, r); /* SRC */
    } else {
        if (n == 32)
            n--;
        alu(e, 0x210000 | (n >> 4) << 20, 5, n & 15, r);
    }
    return 5;
}
static void arithmetic(emitter_t *e, unsigned a, unsigned b, unsigned flags, bool add)
{
    if (flags & C) {
        if (add)
            alu(e, 0x620000, 7, 6, a); /* SALTU result, a */
        else {
            alu(e, 0x620000, 7, a, b);
            emit(e, 0x607070); /* NEG a7,a7 */
            emit(e, 0x01c772); /* ADDI a7,a7,1 */
        }
        set(e, offsetof(gba_cpu_t, carry) / 4, 7);
    }
    if (flags & V) {
        alu(e, 0x300000, 7, a, 6);
        alu(e, 0x300000, 4, b, add ? 6 : a);
        alu(e, 0x100000, 7, 7, 4);
        set(e, offsetof(gba_cpu_t, over) / 4, 7);
    }
}
static void lower(emitter_t *e, const op_t *u, unsigned ref)
{
    if (u->width) {
        /* Only an index into the read-only, prepared pointer array.
         * All transfers at the pointer have displacement zero. */
        emit(e, 0x2342 | ref << 16);
        unsigned size = u->width == 4 ? 2 : u->width == 2 ? 1 : 0;
        if (u->kind == STORE) {
            unsigned src = get(e, u->b, 5);
            emit(e, 0x4402 | size << 12 | src << 4);
            return;
        }
        emit(e, 0x0462 | size << 12);
    } else {
        unsigned a = 0, b = operand(e, u);
        if (u->kind != MOV && u->kind != NOT)
            a = get(e, u->a, 4);
        switch (u->kind) {
        case AND: alu(e, 0x100000, 6, a, b); break;
        case XOR: alu(e, 0x300000, 6, a, b); break;
        case OR: alu(e, 0x200000, 6, a, b); break;
        case MOV: alu(e, 0x200000, 6, b, b); break;
        case MUL: alu(e, 0x820000, 6, a, b); break;
        case BIC:
        case NOT:
            literal(e, 7, 4095);
            alu(e, 0x300000, 6, b, 7);
            if (u->kind == BIC)
                alu(e, 0x100000, 6, a, 6);
            break;
        case RSB: {
            unsigned temp = a;
            a = b;
            b = temp;
        }
            /* fall through */
        case SUB:
        case ADD:
            alu(e, u->kind == ADD ? 0x800000 : 0xc00000, 6, a, b);
            arithmetic(e, a, b, u->flags, u->kind == ADD);
            break;
        }
        if (u->flags & NZ) {
            set(e, offsetof(gba_cpu_t, neg) / 4, 6);
            set(e, offsetof(gba_cpu_t, zero) / 4, 6);
        }
    }
    if (u->dst < 8) {
        alu(e, 0x200000, u->dst + 8, 6, 6);
        e->known |= 1u << u->dst;
        e->dirty |= 1u << u->dst;
    } else if (u->dst != NONE)
        set(e, u->dst, 6);
}
static unsigned generate(uint8_t *p, op_t *ops, unsigned count)
{
    /* None of these instructions consumes a flag. Keep the final writer
     * of each flag, including the carry of a shift before a MOV. */
    unsigned needed = ALL;
    for (unsigned i = count; i--;) {
        ops[i].flags &= needed;
        needed &= ~ops[i].flags;
    }
    emitter_t e = {.code = p};
    emit(&e, 0x004136); /* ENTRY a1,32 */
    unsigned ref = 0;
    for (unsigned i = 0; i < count; ++i) {
        lower(&e, &ops[i], ref);
        ref += ops[i].width != 0;
    }
    for (unsigned i = 0; i < 8; ++i)
        if (e.dirty & (1u << i))
            set(&e, i, 8 + i);
    emit(&e, 0x00f01d); /* RETW.N and padding */
    return e.n;
}

static unsigned aligned(unsigned n)
{
    return (n + 3u) & ~3u;
}
static block_t *compile(jit_t *j, unsigned pc, const uint8_t *ip, unsigned bytes, unsigned step)
{
    op_t ops[OPS];
    ref_t refs[REFS];
    unsigned count = 0, nr = 0, changed = 0, extra = 0;
    int delta[15] = {0};
    /* Leave at least one instruction in this window for the interpreter. */
    while (count < OPS && (count + 1) * step < bytes) {
        const uint8_t *p = ip + count * step;
        op_t *u = &ops[count];
        if (!(step == 2 ? thumb_op(u, rd16(p)) : arm_op(u, rd32(p))))
            break;
        unsigned r = u->dst;
        if (u->width) {
            if (nr == REFS || (changed & (1u << u->a)))
                break;
            int off = delta[u->a] + u->value;
            if (off < -32768 || off > 32767)
                break;
            unsigned mode = u->width | (u->kind == STORE ? WRITE : 0);
            refs[nr++] = (ref_t){u->a, mode, off};
        } else if (u->kind == MUL)
            extra += step == 2 ? 1 : 2;
        if (r != NONE) {
            if (u->b == NONE && r == u->a && (u->kind == ADD || u->kind == SUB))
                delta[r] += u->kind == ADD ? u->value : -u->value;
            else
                changed |= 1u << r;
        }
        count++;
    }
    if (count < 5)
        return NULL;
    unsigned src = sizeof(block_t) + nr * sizeof(ref_t);
    unsigned start = aligned(src + count * step);
    if (j->used + start + MAX_CODE > j->size)
        return NULL;
    uint8_t *out = j->data + j->used;
    unsigned n = generate(out + start, ops, count);
    if (n > MAX_CODE)
        return NULL;
    block_t *b = (block_t *)out;
    *b = (block_t){pc, count, extra, nr, !!ops[count - 1].width};
    memcpy(out + sizeof *b, refs, nr * sizeof *refs);
    memcpy(out + src, ip, count * step);
    j->used += start + aligned(n);
#if defined(__XTENSA__)
    /* S3 shares these two views of SRAM. In QEMU they may be distinct.
     * The instruction mapping only permits aligned word accesses. */
    const word_t *words = (const word_t *)(out + start);
    volatile word_t *insn = (volatile word_t *)((uintptr_t)words + 0x6f0000u);
    for (unsigned i = 0; i < aligned(n) / 4; i++)
        insn[i] = words[i];
    __asm__ volatile ("memw; isync" ::: "memory");
#endif
    return b;
}

#if defined(GBA_JIT_MODEL)
void gba_jit_model(const uint8_t *, gba_cpu_t *, uint8_t *const *);
#endif
/* Recheck every instruction. Blocks and their saved words are aligned,
 * but a Thumb target can start on the second halfword. */
static bool unchanged(const uint8_t *ip, const uint8_t *source, unsigned size)
{
    if (!((uintptr_t)ip & 3)) {
        while (size >= 4) {
            if (*(const word_t *)ip != *(const word_t *)source)
                return false;
            ip += 4;
            source += 4;
            size -= 4;
        }
    }
    for (unsigned i = 0; i < size; i += 2)
        if (*(const half_t *)(ip + i) != *(const half_t *)(source + i))
            return false;
    return true;
}
static bool execute(gba_t *g, const block_t *b, const uint8_t *ip, unsigned step, int *left,
                    unsigned next)
{
    const ref_t *refs = (const ref_t *)(b + 1);
    const uint8_t *source = (const uint8_t *)(refs + b->refs);
    unsigned size = b->count * step;
    unsigned cycles = next + (b->count - 1u) * g->fetch[0] + b->extra;
    if (size >= (unsigned)(g->end - ip) || cycles >= (unsigned)*left ||
        !unchanged(ip, source, size))
        return false;
    uint8_t *p[REFS];
    for (unsigned i = 0; i < b->refs; i++) {
        unsigned a = g->cpu.r[refs[i].base] + refs[i].offset;
        unsigned high = a >> 24, width = refs[i].width & 7;
        bool write = refs[i].width & WRITE;
        if ((a & (width - 1)) || (write && g->loop.watch))
            return false;
        if (high == 3) {
            if (write && g->code == g->iwram)
                return false;
            p[i] = g->iwram + (a & 32767);
        } else {
            if (high != 2 && !(high >= 5 && high <= 13))
                return false;
            if (write && high != 2 && (high > 7 || width == 1 || g->queued))
                return false;
            const gba_link_t *l = &g->link[write][(a >> PAGE_BITS) & (GBA_LINKS - 1)];
            if (l->tag != a >> PAGE_BITS)
                return false;
            p[i] = (uint8_t *)(l->base + a);
        }
        cycles += !write + cost(g, a, width, false);
    }
    cycles += (b->refs - b->last_data) * (g->fetch[1] - g->fetch[0]);
    if (cycles >= (unsigned)*left)
        return false;
    const uint8_t *code = source + aligned(size);
#if defined(GBA_JIT_MODEL)
    gba_jit_model(code, &g->cpu, p);
#elif defined(__XTENSA__)
    typedef void (*function_t)(gba_cpu_t *, uint8_t *const *);
    ((function_t)((uintptr_t)code + 0x6f0000u))(&g->cpu, p);
#endif
    *left -= cycles;
    return true;
}
gba_chunk_t gba_jit_run(gba_t *g, const uint8_t *ip, int left, unsigned next, bool small)
{
    jit_t *j = g->jit;
    unsigned pc = (uint32_t)(uintptr_t)ip + g->code_offset;
    unsigned key = pc | small, site = ((pc >> 1) ^ (pc >> 10)) & (SITES - 1);
    unsigned step = small ? 2 : 4;
    unsigned at = j->at[site];
    block_t *b = (block_t *)(j->data + at);
    if (!g->code_size)
        goto done;
    if (!at || b->pc != key) {
        if (j->heat[site] == 255 || ++j->heat[site] < HOT || !g->code_size)
            goto done;
        b = compile(j, key, ip, (unsigned)(g->end - ip), step);
        if (!b) {
            j->heat[site] = 255;
            goto done;
        }
        j->at[site] = (uint8_t *)b - j->data;
        j->heat[site] = 0;
    }
    if (execute(g, b, ip, step, &left, next)) {
        j->translated[small] += b->count;
        ip += step * b->count;
        next = g->fetch[b->last_data];
    }
done:
    return (gba_chunk_t){ip, left, next};
}
#endif
