#pragma once
#include "gba/gba.h"
#include <string.h>
#if defined(__XTENSA__) || defined(GBA_JIT_MODEL)
#define GBA_JIT 1
#ifdef GBA_IRAM
gba_result_t gba_frame_body(gba_t *, unsigned, gba_line_t);
#endif
enum { GBA_SITES = 512 };
typedef struct gba_jit {
    unsigned used, size;
    uint32_t translated[2];
    uint16_t at[GBA_SITES];
    uint8_t heat[GBA_SITES];
    uint8_t data[];
} jit_t;

static inline unsigned gba_site(uint32_t pc)
{
    return ((pc >> 1) ^ (pc >> 10)) & (GBA_SITES - 1);
}
/* Avoid crossing into flash on every back edge of an untranslatable
 * loop. A failed collision may leave another block in the same slot. */
static inline bool gba_candidate(const gba_t *g, const uint8_t *ip)
{
    const jit_t *j = g->jit;
    unsigned site = gba_site((uint32_t)(uintptr_t)ip + g->code_offset);
    return j && (j->heat[site] != 255 || j->at[site]);
}
size_t gba_jit_init(gba_t *, size_t);
typedef struct {
    const uint8_t *ip;
    int left;
    unsigned next;
} gba_chunk_t;
gba_chunk_t gba_jit_run(gba_t *, const uint8_t *, int, unsigned, bool);
#else
#define GBA_JIT 0
#endif
#define NEG   0x80000000u
#define ZERO  0x40000000u
#define CARRY 0x20000000u
#define OVER  0x10000000u
enum { THUMB = 32, DISABLE = 128 };
#define LIKELY(x)   __builtin_expect_with_probability(!!(x), 1, 0.999)
#define UNLIKELY(x) __builtin_expect_with_probability(!!(x), 0, 0.999)
#define REG(off) g->io[(off) >> 1]
/* Memory of the console through a pointer that is known to be aligned. The LX7
 * would load such a word from four bytes if it came from a byte pointer. */
typedef uint16_t __attribute__((may_alias)) half_t;
typedef uint32_t __attribute__((may_alias)) word_t;
static inline uint32_t rd16(const uint8_t *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}
static inline uint32_t rd32(const uint8_t *p)
{
    return rd16(p) | (rd16(p + 2) << 16);
}
static inline void wr16(uint8_t *p, uint32_t v)
{
    p[0] = v;
    p[1] = v >> 8;
}
static inline void wr32(uint8_t *p, uint32_t v)
{
    wr16(p, v);
    wr16(p + 2, v >> 16);
}
static inline uint32_t io32(const gba_t *g, unsigned a)
{
    return REG(a) | ((uint32_t)REG(a + 2) << 16);
}
static inline uint32_t rotate(uint32_t v, unsigned n)
{
    n &= 31;
    return (v >> n) | (v << ((-n) & 31));
}
static inline uint32_t sign_ext(uint32_t v, unsigned bits)
{
    return (uint32_t)((int32_t)(v << (32 - bits)) >> (32 - bits));
}
static inline void jump(gba_cpu_t *c, uint32_t a)
{
    c->pipe_pc = 0;
    c->pc = a & (c->psr & THUMB ? ~1u : ~3u);
}
uint32_t gba_read(gba_t *, uint32_t, unsigned width);
void gba_write(gba_t *, uint32_t, uint32_t, unsigned width);
uint8_t *gba_page(gba_t *, unsigned tag, bool write);
static inline unsigned cost(const gba_t *g, unsigned addr, unsigned w, bool sequential)
{
    return g->wait[sequential][w == 4][(addr >> 24) & 15];
}
void gba_io(gba_t *, unsigned addr, unsigned value, unsigned mask);
/* Reads and writes without their clocks. gba_link gives the page of an address, or
 * NULL when it has to go the long way, which gba_data is. */
uint32_t gba_look(gba_t *, uint32_t, unsigned width);
uint32_t gba_data(gba_t *, uint32_t, unsigned width);
void gba_store(gba_t *, uint32_t, uint32_t, unsigned width);
uint8_t *gba_link(gba_t *, uint32_t, bool write);
void gba_unlink(gba_t *);
enum {
    GBA_PACK_BYTES = 6 * GBA_PAGE,
    GBA_PACK_PENDING = GBA_PACK_BYTES - GBA_PAGE / 2 - 4
};
bool gba_unpack_half(const gba_t *, unsigned, const uint8_t *, uint8_t *);
void gba_unpack_page(const gba_t *, unsigned, uint8_t *);
void gba_sync(gba_t *);
static inline unsigned gba_prescale(unsigned control)
{
    static const uint8_t shifts[] = {0, 6, 8, 10};
    return shifts[control & 3];
}
void gba_execute(gba_t *);
void gba_flush_rows(gba_t *);
/* A write to the palette, VRAM or OAM cannot pass an earlier scanline. */
static inline void video_write(gba_t *g, unsigned region)
{
    if (region - 5 < 3 && g->queued)
        gba_flush_rows(g);
}
/* Optional whole rounds of IWRAM copy loops. The interpreter checks
 * the closing branch and passes its local target and remaining clocks. */
int gba_arm_weave(gba_t *g, const uint8_t *ip, int left);
int gba_arm_copy(gba_t *g, const uint8_t *ip, int left);
int gba_arm_pairs(gba_t *g, const uint8_t *ip, int left, bool each);
int gba_timer_wait(gba_t *g, const uint8_t *ip, int left);
int gba_thumb_copy(gba_t *g, const uint8_t *ip, int left);
int gba_stack_copy(gba_t *g, const uint8_t *ip, int left);
/* The flags of an addition and of a subtraction, for the loops of mix.c. */
void gba_added(gba_cpu_t *, uint32_t, uint32_t);
void gba_taken(gba_cpu_t *, uint32_t, uint32_t);
/* Loops that mix.c knows, by the jump back that closes a round: a key of it, the words
 * in front of its target, all words of the loop, what it does and a hash of the words.
 * GBA_MORE names a file with more of them for the tests. */
#ifdef GBA_MORE
#include GBA_MORE
#else
#define GBA_MORE_LOOPS(X)
#endif
#define GBA_LOOPS(X)                                                                               \
    X(0x7d29, 2, 27, VOICE_LR, 0x2b3a4d28, 0x9f848d35)                                             \
    X(0x7d29, 2, 27, VOICE_R9, 0x2be7c87e, 0x6799e5e1)                                             \
    X(0xdb1e, 0, 15, ECHO, 0x1e30405a, 0xefe3fafa)                                                 \
    X(0x1912, 2, 15, PLAIN, 0x2d219b00, 0xa30c8a7f)                                                \
    X(0x8c51, 0, 42, CLIP, 0x2b1f6637, 0xdec43346)                                                 \
    X(0x7858, 0, 46, UPPER_4, 0x70fc2700, 0xbf4e6ce2)                                              \
    X(0xe51a, 0, 13, UPPER_1, 0xb5b011e4, 0xe29aef00)                                              \
    X(0xdc6f, 0, 58, FOLD, 0x3ad5e3a7, 0xbe560290)                                                 \
    X(0x547e, 0, 66, CLIP_128, 0x3c7891af, 0x6835a02c)                                             \
    X(0xe049, 0, 38, ADD_4, 0xa48c5154, 0x3cf30d3f)                                                \
    X(0x7f16, 0, 11, ADD_1, 0xaf13d251, 0x97f1d94d)                                                \
    X(0xd64d, 0, 40, PACKED_1, 0x9c94e941, 0x94309e2a)                                             \
    X(0xd64d, 0, 40, PACKED_2, 0x90b2e04d, 0x06032520)                                             \
    X(0xa725, 0, 19, SINGLE, 0x49247437, 0xd0a19eeb)                                               \
    GBA_MORE_LOOPS(X)
static inline unsigned gba_key(uint32_t op)
{
    return op * 0xccfe1ba1u >> 16;
}
/* Whether a jump may close such a loop, worked out before anything is looked up. The
 * factor above was chosen so that the short jumps of other loops do not pass. */
static inline bool gba_mixes(uint32_t op)
{
#define HIGH_BIT(key, before, words, what, one, two) | 1u << ((key) >> 11)
#define NEXT_BIT(key, before, words, what, one, two) | 1u << ((key) >> 6 & 31)
    unsigned key = gba_key(op);
    uint32_t high = 0u GBA_LOOPS(HIGH_BIT), next = 0u GBA_LOOPS(NEXT_BIT);
    return high >> (key >> 11) & next >> (key >> 6 & 31) & 1;
#undef HIGH_BIT
#undef NEXT_BIT
}
/* A loop within a loop begins two words later: they do not share a place. */
#define GBA_ODD(ip) ((uintptr_t)(ip) >> 3 & 1)
typedef struct {
    int left;
    const uint8_t *ip;
} mixed_t;
/* As many whole rounds of such a loop as there is time for, from the target of its
 * jump. Clocks and place stay when there is none. */
mixed_t gba_mix(gba_t *, uint32_t op, const uint8_t *ip, int left);
/* Jumps back before a loop is watched again, and the clocks that a round may take. */
enum { GBA_WAIT = 4, GBA_REVISIT = 64, GBA_ROUND = 6000 };
/* Ends the watch over a loop: something happened that a round does not repeat. */
void gba_drop(gba_t *);
/* Brings the processor of a loop that sleeps up to the clock. */
void gba_wake(gba_t *);
static inline void gba_fail(gba_t *g, gba_result_t why)
{
    g->error = why;
    g->limit = 0;
}
void gba_irq(gba_t *);
void gba_hblank(gba_t *);
void gba_swi(gba_t *, unsigned fn);
void gba_render(gba_t *, gba_line_t);
void gba_render_list(gba_t *, gba_line_t, const uint8_t *);
void gba_objects(const gba_t *, uint8_t *, unsigned first, unsigned count);
void gba_uniform(gba_t *, unsigned tag, uint32_t value);
unsigned gba_chip_read(gba_t *, unsigned addr);
void gba_chip_write(gba_t *, unsigned addr, unsigned byte);
void gba_serial_start(gba_t *, unsigned count);
unsigned gba_serial_read(gba_t *);
void gba_serial_write(gba_t *, unsigned bit);
unsigned gba_copy(gba_t *, uint32_t from, uint32_t to, unsigned count, unsigned width);
void gba_fill(gba_t *, unsigned start, unsigned bytes, uint32_t value);
static inline uint32_t read_word(gba_t *g, uint32_t a)
{
    return rotate(gba_read(g, a, 4), 8 * (a & 3));
}
static inline uint32_t read_half(gba_t *g, uint32_t a, bool sign)
{
    if (sign && (a & 1))
        return sign_ext(gba_read(g, a, 1), 8);
    unsigned v = gba_read(g, a, 2);
    return sign ? sign_ext(v, 16) : rotate(v, (a & 1) * 8);
}
static inline unsigned vaddr(unsigned a)
{
    a &= 0x1ffff;
    return a >= 0x18000 ? a - 0x8000 : a;
}
enum {
    PAGE_BITS = 9,
    INSIDE = GBA_PAGE - 1,
    WORK_PAGES = 262144 / GBA_PAGE,
    SAVE_BASE = WORK_PAGES,
    CART_BASE = GBA_WRITABLE
};
_Static_assert(1 << PAGE_BITS == GBA_PAGE, "one page size");
/* The EEPROM shares the last cartridge region. A ROM over 16 MiB leaves it 256 bytes. */
static inline bool serial(const gba_t *g, uint32_t a)
{
    return (a >> 24) == 13 && g->chip == GBA_EEPROM &&
           (g->size <= GBA_MAX / 2 || (a & 0xffffff) >= 0xffff00);
}
static inline unsigned rom_tag(uint32_t a)
{
    return CART_BASE + ((a & 0x1ffffff) >> PAGE_BITS);
}
static inline const uint8_t *cartridge(gba_t *g, uint32_t a)
{
    return gba_page(g, rom_tag(a), false);
}
