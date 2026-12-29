#pragma once
#include "gba/gba.h"
#include <string.h>
#define NEG   0x80000000u
#define ZERO  0x40000000u
#define CARRY 0x20000000u
#define OVER  0x10000000u
enum { THUMB = 32, DISABLE = 128 };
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
void gba_sync(gba_t *);
void gba_execute(gba_t *);
enum { GBA_WAIT = 4 }; /* jumps back before a loop is watched again */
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
void gba_swi(gba_t *, unsigned fn);
void gba_render(gba_t *, gba_line_t);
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
