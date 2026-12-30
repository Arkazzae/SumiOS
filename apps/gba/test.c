#include "test.h"
#include "../../components/gba/src/internal.h"
#include "builtin.h"
#include "console.h"
#include "machine.h"
#include "xtensa.h"
#if GBA_JIT
#include "blocks.h"
#endif
#include "stage/stage.h"

extern const os_app_t app_gba;
static _Alignas(gba_t) uint8_t ram[OS_BLOCK_MAX];
static gba_t *const g = (gba_t *)(void *)ram;
static uint8_t pages[GBA_WRITABLE * GBA_PAGE];
static uint32_t hash;
static bool read_rom(void *user, unsigned off, void *data, unsigned bytes)
{
    (void)user;
    CHECK(off + bytes <= sizeof sun_rom);
    memcpy(data, sun_rom + off, bytes);
    return true;
}
static bool broken;
static bool spill(void *user, unsigned offset, void *data, bool write)
{
    (void)user;
    if (broken && !write)
        return false;
    CHECK(offset + GBA_PAGE <= sizeof pages);
    if (write)
        memcpy(pages + offset, data, GBA_PAGE);
    else
        memcpy(data, pages + offset, GBA_PAGE);
    return true;
}
static void capture(void *user, unsigned y, const uint16_t *p)
{
    (void)user;
    CHECK(y < 160);
    for (unsigned x = 0; x < 240; x++)
        hash = (hash ^ p[x]) * 16777619u;
}
static void demo(void)
{
    CHECK_EQ(gba_init(g, 1024, NULL, sizeof sun_rom, read_rom, NULL), GBA_MEMORY);
    size_t least = sizeof(gba_t) + 34 * GBA_PAGE + 4;
    CHECK_EQ(gba_init(g, least - 1, NULL, sizeof sun_rom, read_rom, NULL), GBA_MEMORY);
    CHECK_EQ(gba_init(g, least, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
    CHECK_EQ(g->slots, 34);
    CHECK_EQ(gba_init(g, least + GBA_PAGE - 1, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
    CHECK_EQ(g->slots, 34);
    CHECK_EQ(gba_init(g, sizeof ram, NULL, 0, read_rom, NULL), GBA_BAD);
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
    /* Cumulative BGR555 hashes from the SolOS Rust implementation. */
    hash = 2166136261u;
    for (int i = 0; i < 60; i++) {
        unsigned pad = i == 8 ? GBA_START : i >= 10 && i < 28 ? GBA_UP : 0;
        CHECK_EQ(gba_frame(g, pad, capture), GBA_OK);
        if (i == 6)
            CHECK_EQ(hash, 0xb3aad06au);
        if (i == 12)
            CHECK_EQ(hash, 0xb032b1b4u);
    }
    CHECK_EQ(hash, 0xeb46921au);
    CHECK_EQ(g->oam[0], 36);
    CHECK_EQ(g->swapped, 0);
}
static void begin(gba_chip_t chip)
{
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, spill), GBA_OK);
    gba_chip(g, chip);
}
/* A large allocation, as on hardware. Check that the packed copy and
 * the ordinary file can exchange ownership without losing a dirty page. */
static void packed_pages(void)
{
    static _Alignas(gba_t) uint8_t large[240 * 1024];
    gba_t *p = (gba_t *)(void *)large;
    CHECK_EQ(gba_init(p, sizeof large, NULL, sizeof sun_rom, read_rom, spill), GBA_OK);
    CHECK(p->pack && p->pack_end == 0);
    CHECK(p->pack >= p->pool + p->slots * GBA_PAGE + 4);
    CHECK(p->pack + GBA_PACK_BYTES <= large + sizeof large);
    gba_chip(p, GBA_FLASH128);
    uint8_t page[GBA_PAGE], got[GBA_PAGE];
    memset(page, 0xff, sizeof page);
    page[3] = 55;
    CHECK(gba_save_page(p, 0, page, true));
    for (unsigned i = 0; i < p->slots + 12; i++)
        gba_store(p, 0x02000004 + i * GBA_PAGE, i + 1, 4);
    CHECK(!p->resident[SAVE_BASE]);
    CHECK(p->pack_end && p->pack_end <= GBA_PACK_BYTES);
    CHECK_EQ(p->writes, 0);
    CHECK(gba_save_page(p, 0, got, false));
    CHECK(!memcmp(got, page, sizeof page));
    CHECK_EQ(p->reads, 1); /* Cartridge header only. */
    /* Alternate short and long matches, incompressible data and fills. */
    static uint8_t expected[256][GBA_PAGE];
    for (unsigned pass = 0; pass < 3; pass++) {
        p->reads = p->writes = 0;
        for (unsigned i = 0; i < 256; i++) {
            uint8_t *data = expected[i];
            unsigned seed = 113 * (i + 1) + pass;
            memset(data, pass * 51, GBA_PAGE);
            unsigned count = pass == 2 ? 0 : (i % 5 == 0 ? GBA_PAGE : (seed & 127));
            for (unsigned n = 0; n < count; n++) {
                seed = seed * 1664525u + 1013904223u;
                data[n] = seed >> 24;
            }
            CHECK(gba_save_page(p, i, data, true));
        }
        if (pass == 0)
            CHECK(p->writes && p->pack_end);
        for (unsigned i = 0; i < 256; i++) {
            unsigned k = (i * 97) & 255;
            CHECK(gba_save_page(p, k, got, false));
            CHECK(!memcmp(got, expected[k], GBA_PAGE));
        }
        CHECK_EQ(p->error, GBA_OK);
        CHECK(p->pack_end <= GBA_PACK_BYTES);
    }
    gba_fill(p, 0x02000000, 262144, 0);
    CHECK_EQ(p->pack_end, 0);

    /* Force several pairs of half sectors. A save is a read, not an
     * eviction. Neither half can lose its owner on repeated saves. */
    CHECK_EQ(gba_init(p, sizeof large, NULL, sizeof sun_rom, read_rom, spill), GBA_OK);
    gba_chip(p, GBA_FLASH128);
    for (unsigned i = 0; i < 256; i++) {
        memset(expected[i], 0, GBA_PAGE);
        for (unsigned j = 0; j < 104; j++)
            expected[i][j] = i + j;
        CHECK(gba_save_page(p, i, expected[i], true));
    }
    unsigned pairs = 0;
    for (unsigned i = 0; i < 256; i++) {
        unsigned tag = SAVE_BASE + i, b = p->back[tag];
        if ((b & 0x3000) != 0x2000 || p->resident[tag])
            continue;
        unsigned other = p->fill[tag] & 65535;
        CHECK(other >= SAVE_BASE && other < GBA_WRITABLE && other != tag);
        CHECK_EQ(p->back[other], b | 0x1000);
        unsigned mate = other - SAVE_BASE;
        for (unsigned j = 0; j < 2; j++) {
            CHECK(gba_save_page(p, i, got, false));
            CHECK(!memcmp(got, expected[i], GBA_PAGE));
            CHECK(gba_save_page(p, mate, got, false));
            CHECK(!memcmp(got, expected[mate], GBA_PAGE));
            CHECK_EQ(p->back[tag], b);
        }
        /* Corruption of the first half must be reported before a save.
         * The other half has its own check. */
        size_t at = ((b & 0xfff) - 1) * GBA_PAGE;
        pages[at] ^= 1;
        CHECK(!gba_save_page(p, i, got, false));
        CHECK_EQ(p->error, GBA_IO);
        p->error = GBA_OK;
        CHECK(gba_save_page(p, mate, got, false));
        CHECK(!memcmp(got, expected[mate], GBA_PAGE));
        pages[at] ^= 1;
        memset(expected[i], 0xff, GBA_PAGE);
        CHECK(gba_save_page(p, i, expected[i], true));
        CHECK(gba_save_page(p, mate, got, false));
        CHECK(!memcmp(got, expected[mate], GBA_PAGE));
        pairs++;
    }
    CHECK(pairs > 1);
    for (unsigned i = 0; i < 256; i++) {
        CHECK(gba_save_page(p, i, got, false));
        CHECK(!memcmp(got, expected[i], GBA_PAGE));
    }
}
static void paging(void)
{
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, spill), GBA_OK);
    gba_fill(g, 0x02000000, 262144, 0x12345678);
    CHECK_EQ(g->used, 1);
    CHECK_EQ(gba_read(g, 0x0203fffe, 2), 0x1234);
    for (unsigned i = 0; i < 256; i++) {
        if (!(i % 32))
            g->reads = g->writes = 0;
        gba_write(g, 0x02000004 + i * 1024, 0x43210000 + i, 4);
    }
    CHECK(g->swapped > 0);
    for (unsigned i = 0; i < 256; i++) {
        if (!(i % 32))
            g->reads = g->writes = 0;
        CHECK_EQ(gba_read(g, 0x02000004 + i * 1024, 4), 0x43210000 + i);
        CHECK_EQ(gba_read(g, 0x02000008 + i * 1024, 4), 0x12345678);
    }
    /* Whole KiB take no clocks, words at the edges six each. */
    g->penalty = 0;
    gba_fill(g, 0x02000200, 2048, 7);
    CHECK_EQ(g->penalty, 256 * 6);
    CHECK_EQ(gba_read(g, 0x020009fc, 4), 7);
    gba_fill(g, 0x02000000, 262144, 0);
    CHECK_EQ(gba_read(g, 0x02000004, 4), 0);
    CHECK_EQ(gba_read(g, 0x0203fc04, 4), 0);
    CHECK_EQ(g->error, GBA_OK);
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
    for (unsigned i = 0; i <= g->slots; i++)
        gba_write(g, 0x02000004 + i * 1024, i + 1, 4);
    CHECK_EQ(g->error, GBA_MEMORY);
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, spill), GBA_OK);
    /* A busy frame only takes longer. The guard is far behind the busiest game. */
    for (unsigned i = 0; i < 1024; i++)
        gba_write(g, 0x02000004 + (i & 255) * 1024, i + 1, 4);
    CHECK_EQ(g->error, GBA_OK);
    CHECK(g->reads + g->writes > 1000);
    g->reads = GBA_IO_LIMIT;
    for (unsigned i = 0; i < 256; i++)
        gba_write(g, 0x02000004 + i * 1024, i + 1, 4);
    CHECK_EQ(g->error, GBA_BUSY);
    /* A page that could not be read must not pass for one that was. */
    begin(GBA_SRAM);
    for (unsigned i = 0; i < 256; i++)
        gba_write(g, 0x02000004 + i * 1024, i + 1, 4);
    broken = true;
    CHECK(!g->resident[0]);
    CHECK_EQ(gba_read(g, 0x02000004, 4), 0);
    CHECK_EQ(g->error, GBA_IO);
    broken = false;
    g->error = GBA_OK;
    CHECK_EQ(gba_read(g, 0x02000004, 4), 1);
}
/* A second access after a miss keeps a working page through a stream,
 * including a wrap of the 16-bit age counter. After a longer absence it
 * must still be evicted and read back with its most recent change. */
static void streamed_pages(void)
{
    size_t bytes = sizeof(gba_t) + 40 * GBA_PAGE + 4;
    CHECK_EQ(gba_init(g, bytes, NULL, sizeof sun_rom, read_rom, spill), GBA_OK);
    CHECK_EQ(g->slots, 40);
    g->clock = 65520;
    g->stamp[0] = g->clock;
    for (unsigned i = 0; i < 40; i++)
        gba_store(g, 0x02000000 + i * GBA_PAGE, i + 1, 4);
    unsigned at = 0x02000000 + 4 * GBA_PAGE;
    CHECK_EQ(gba_data(g, at, 4), 5);
    gba_store(g, at, 0x12345678, 4);
    for (unsigned i = 40; i < 132; i++)
        gba_store(g, 0x02000000 + i * GBA_PAGE, i + 1, 4);
    CHECK(g->resident[4]);
    for (unsigned i = 132; i < 250; i++)
        gba_store(g, 0x02000000 + i * GBA_PAGE, i + 1, 4);
    CHECK(!g->resident[4]);
    CHECK_EQ(gba_data(g, at, 4), 0x12345678);
    CHECK_EQ(g->error, GBA_OK);
}
/* At clock 2 the cyclic scan starts at slot 3 in a 40-slot pool.
 * A read burst should keep that reused page and discard its neighbour.
 * A mixed burst still picks the first clean page. */
static void burst_pages(void)
{
    static const unsigned reads[] = {48, 49, 65, 2, 3, 3};
    static const unsigned expected[] = {0, 4, 3, 0, 4, 0};
    for (unsigned variant = 0; variant < 6; variant++) {
        size_t bytes = sizeof(gba_t) + 40 * GBA_PAGE + 4;
        CHECK_EQ(gba_init(g, bytes, NULL, sizeof sun_rom, read_rom, spill), GBA_OK);
        for (unsigned i = 0; i < 39; i++) {
            CHECK(gba_page(g, i, true));
            gba_uniform(g, i, i + 1);
        }
        g->clock = 1;
        CHECK(gba_page(g, 2, false) == g->pool + 3 * GBA_PAGE);
        g->reads = reads[variant];
        g->writes = variant == 2 || variant == 5;
        g->read_burst = variant >= 3;
        unsigned victim = expected[variant];
        CHECK(gba_page(g, 39, true) == g->pool + victim * GBA_PAGE);
        CHECK_EQ(gba_data(g, 0x02000000 + 2 * GBA_PAGE, 4), 3);
        CHECK_EQ(gba_data(g, 0x02000000 + 3 * GBA_PAGE, 4), 4);
        CHECK_EQ(g->error, GBA_OK);
    }
}
#if GBA_JIT
static void rejected_site(void)
{
    begin(GBA_SRAM);
    const uint8_t *ip = g->iwram + 8;
    g->code_offset = 0x03000000 - (uint32_t)(uintptr_t)g->iwram;
    unsigned site = gba_site(0x03000008);
    jit_t *j = g->jit;
    CHECK(j && gba_candidate(g, ip));
    j->heat[site] = 255;
    CHECK(!gba_candidate(g, ip));
    j->at[site] = 4; /* Another block with a colliding key. */
    CHECK(gba_candidate(g, ip));
}
#endif
static void unlock(unsigned command)
{
    gba_write(g, 0x0e005555, 0xaa, 1);
    gba_write(g, 0x0e002aaa, 0x55, 1);
    gba_write(g, 0x0e005555, command, 1);
}
static void program(unsigned a, unsigned v)
{
    unlock(0xa0);
    gba_write(g, 0x0e000000 + a, v, 1);
}
static void flash(void)
{
    begin(GBA_FLASH64);
    CHECK_EQ(gba_chip_bytes(g), 65536);
    unlock(0x90);
    CHECK_EQ(gba_read(g, 0x0e000000, 1), 0xbf);
    CHECK_EQ(gba_read(g, 0x0e000001, 1), 0xd4);
    unlock(0xf0);
    CHECK_EQ(gba_read(g, 0x0e000000, 1), 0xff);
    CHECK(!g->dirty);
    /* A plain write is no command. Programming clears bits, only erasing sets them. */
    gba_write(g, 0x0e008000, 0, 1);
    CHECK_EQ(gba_read(g, 0x0e008000, 1), 0xff);
    program(0x8000, 0x3c);
    CHECK(g->dirty);
    program(0x8000, 0xf0);
    CHECK_EQ(gba_read(g, 0x0e008000, 1), 0x30);
    program(0x8fff, 1);
    program(0x9000, 2);
    unlock(0x80);
    gba_write(g, 0x0e005555, 0xaa, 1);
    gba_write(g, 0x0e002aaa, 0x55, 1);
    gba_write(g, 0x0e008000, 0x30, 1);
    CHECK_EQ(gba_read(g, 0x0e008000, 1), 0xff);
    CHECK_EQ(gba_read(g, 0x0e008fff, 1), 0xff);
    CHECK_EQ(gba_read(g, 0x0e009000, 1), 2);
    unlock(0xb0); /* It has one bank. */
    gba_write(g, 0x0e000000, 1, 1);
    CHECK_EQ(gba_read(g, 0x0e009000, 1), 2);

    begin(GBA_FLASH128);
    CHECK_EQ(gba_chip_bytes(g), 131072);
    unlock(0x90);
    CHECK_EQ(gba_read(g, 0x0e000000, 1), 0x62);
    CHECK_EQ(gba_read(g, 0x0e000001, 1), 0x13);
    unlock(0xf0);
    program(7, 11);
    unlock(0xb0);
    gba_write(g, 0x0e000000, 1, 1);
    CHECK_EQ(gba_read(g, 0x0e000007, 1), 0xff);
    program(7, 12);
    uint8_t page[GBA_PAGE];
    CHECK(gba_save_page(g, 0, page, false) && page[7] == 11 && page[8] == 255);
    CHECK(gba_save_page(g, 65536 / GBA_PAGE, page, false) && page[7] == 12);
    CHECK(!gba_save_page(g, 131072 / GBA_PAGE, page, false));
    /* A page of the save that lies on the card is read past the pool. */
    for (unsigned i = 0; i < g->slots + 8; i++)
        gba_write(g, 0x02000008 + i * 1024, i + 1, 4);
    unsigned used = g->tag[0];
    const uint8_t *low = g->resident + SAVE_BASE, *high = low + 65536 / GBA_PAGE;
    CHECK(!*low && !*high);
    CHECK(gba_save_page(g, 0, page, false) && page[7] == 11);
    CHECK(gba_save_page(g, 65536 / GBA_PAGE, page, false) && page[7] == 12);
    CHECK(!*low && !*high && g->tag[0] == used);
    unlock(0x80);
    gba_write(g, 0x0e005555, 0xaa, 1);
    gba_write(g, 0x0e002aaa, 0x55, 1);
    gba_write(g, 0x0e005555, 0x10, 1);
    CHECK(gba_save_page(g, 0, page, false) && page[7] == 255);
    CHECK(gba_save_page(g, 65536 / GBA_PAGE, page, false) && page[7] == 255);
    CHECK_EQ(g->error, GBA_OK);
}
/* Send or fetch a run of bits as the library does, with DMA 3. */
static void bits(unsigned count, bool in)
{
    uint32_t work = 0x03000100, port = 0x0d000000;
    gba_write(g, 0x040000d4, in ? port : work, 4);
    gba_write(g, 0x040000d8, in ? work : port, 4);
    gba_write(g, 0x040000dc, 0x80000000u | count, 4);
    g->cpu.pc = 0x03000000;
    wr32(g->iwram, 0xeafffffe);
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
}
static unsigned queue(unsigned at, unsigned v, unsigned count)
{
    while (count--)
        wr16(g->iwram + 0x100 + 2 * at++, (v >> count) & 1);
    return at;
}
static void eeprom(unsigned width)
{
    begin(GBA_EEPROM);
    CHECK_EQ(gba_chip_bytes(g), 8192);
    unsigned at = queue(queue(0, 2, 2), 37, width);
    queue(queue(queue(at, 0x81234567, 32), 0x89abcdef, 32), 0, 1);
    bits(2 + width + 64 + 1, false);
    CHECK_EQ(gba_read(g, 0x0d000000, 2), 1);
    CHECK_EQ(g->width, width);
    CHECK(g->dirty);
    uint8_t page[GBA_PAGE];
    CHECK(gba_save_page(g, 0, page, false));
    static const uint8_t want[] = {0x81, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef, 0xff};
    CHECK(!memcmp(page + 37 * 8, want, sizeof want) && page[37 * 8 - 1] == 0xff);
    CHECK(!gba_save_page(g, 8192 / GBA_PAGE, page, false));
    queue(queue(queue(0, 3, 2), 37, width), 0, 1);
    bits(2 + width + 1, false);
    bits(68, true);
    for (unsigned i = 0; i < 68; i++)
        CHECK_EQ(rd16(g->iwram + 0x100 + 2 * i),
                 i < 4 ? 0u : (want[(i - 4) / 8] >> (7 - (i - 4) % 8)) & 1u);
    CHECK_EQ(gba_read(g, 0x0d000000, 2), 1);
}
/* ADDS r0, #1 and a branch back to it, in the cartridge. */
static uint8_t loop_rom[1024];
static bool read_loop(void *user, unsigned off, void *data, unsigned bytes)
{
    (void)user;
    CHECK(off + bytes <= sizeof loop_rom);
    memcpy(data, loop_rom + off, bytes);
    return true;
}
static unsigned loops(unsigned waits)
{
    loop_rom[0xb2] = 0x96;
    for (unsigned i = 0; i < 200; i += 2)
        wr16(loop_rom + 0x100 + i, 0x3001);
    wr16(loop_rom + 0x100 + 200, 0xe79a);
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof loop_rom, read_loop, NULL), GBA_OK);
    gba_write(g, 0x04000204, waits, 2);
    g->cpu.pc = 0x08000100;
    g->cpu.psr |= THUMB;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    return g->cpu.r[0];
}
static void prefetch(void)
{
    /* 160 lines of 1232 clocks: three a fetch, two with short waits, one with
     * the prefetch buffer. The branch adds a first and a second fetch. */
    unsigned slow = loops(0), quick = loops(0x10), ahead = loops(0x4010);
    CHECK(slow / 100 == 160 * 1232 / (101 * 3 + 5 + 3));
    CHECK(quick / 100 == 160 * 1232 / (101 * 2 + 5 + 2));
    CHECK(ahead / 100 == 160 * 1232 / (101 * 1 + 5 + 2));
    /* A loop that waits for line 100, across two pages, goes on exactly with the line.
     * Then rounds of 3 + 3 + 8 clocks. */
    static const uint16_t wait[] = {0x8808, 0x2864, 0xd1fc, 0x3201, 0xe7fd};
    for (unsigned i = 0; i < 5; i++)
        wr16(loop_rom + 0x1fe + 2 * i, wait[i]);
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof loop_rom, read_loop, NULL), GBA_OK);
    g->cpu.pc = 0x080001fe;
    g->cpu.psr |= THUMB;
    g->cpu.r[1] = 0x04000006;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.r[2], 5280);
    CHECK_EQ(g->cycles, 2);
}
static void bios(void)
{
    /* LZ77 from the BIOS does nothing. It read a length from there before. */
    begin(GBA_SRAM);
    g->latch = ~0u;
    g->cpu.r[0] = 0;
    g->cpu.r[1] = 0x02000000;
    gba_swi(g, 0x11);
    CHECK_EQ(g->error, GBA_OK);
    CHECK_EQ(gba_read(g, 0x02000000, 4), 0);
}
/* Whole runs of a page have to leave what one unit after another does, at its clocks. */
static uint8_t before[8192], after[8192];
static void take(uint8_t *data, unsigned a)
{
    for (unsigned i = 0; i < 8192; i++)
        data[i] = gba_data(g, a + i, 1);
}
static void copies(void)
{
    static const struct {
        unsigned from, to, count, width;
    } kinds[] = {
        {0x020001f4, 0x03000206, 700, 2},  {0x020001f4, 0x03000204, 700, 4},
        {0x03000400, 0x03000402, 900, 2},  {0x03000404, 0x03000400, 900, 4},
        {0x02000100, 0x02004102, 1000, 2}, {0x02000100, 0x02004104, 1000, 4},
        {0x02000300, 0x06000000, 1500, 2}, {0x08000100, 0x020007fc, 50, 4},
        {0x02000000, 0x02000800, 1, 2},    {0x020001fe, 0x02000004, 333, 2},
    };
    for (unsigned k = 0; k < 2 * sizeof kinds / sizeof *kinds; k++) {
        unsigned from = kinds[k / 2].from, to = kinds[k / 2].to, n = kinds[k / 2].count,
                 w = kinds[k / 2].width, base = to & ~1023u, source = from & ~255u, clocks;
        begin(GBA_SRAM);
        for (unsigned i = 0; i < 4096; i += 4) {
            gba_store(g, 0x02000000 + i, i * 0x9e3779b1u ^ i << 9, 4);
            gba_store(g, 0x03000000 + i, i * 0x85ebca6bu, 4);
        }
        /* A page of one value in the source and one that the copy meets. */
        for (unsigned i = 1536; i < 2048; i += 4)
            gba_store(g, 0x02000000 + i, 0, 4);
        take(before, source);
        take(after, base);
        for (unsigned i = 0; i < n * w; i++) {
            unsigned a = from + i, near = a - base;
            after[to - base + i] = near < 8192 ? after[near] : before[a - source];
        }
        clocks = n * (cost(g, from, w, false) + cost(g, to, w, false));
        g->penalty = 0;
        if (k & 1) {
            gba_store(g, 0x040000d4, from, 4);
            gba_store(g, 0x040000d8, to, 4);
            gba_store(g, 0x040000dc, n, 2);
            gba_store(g, 0x040000de, 0x8000 | (w == 4 ? 0x400 : 0), 2);
            g->cpu.pc = 0x080000c0;
            CHECK(g->dma_ready);
            g->cpu.halted = true;
            CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
        } else {
            g->cpu.r[0] = from;
            g->cpu.r[1] = to;
            g->cpu.r[2] = n | (w == 4 ? 1 << 26 : 0);
            gba_swi(g, 11);
            CHECK_EQ(g->penalty, clocks + 20);
        }
        take(before, base);
        CHECK(!memcmp(before, after, sizeof after));
        CHECK_EQ(g->error, GBA_OK);
    }
    /* A DMA that steps back in the target, and one that stays there. */
    for (unsigned mode = 1; mode < 3; mode++) {
        begin(GBA_SRAM);
        for (unsigned i = 0; i < 16; i++)
            gba_store(g, 0x02000000 + 2 * i, 0x1111 + i, 2);
        gba_store(g, 0x040000d4, 0x02000000, 4);
        gba_store(g, 0x040000d8, 0x03000040, 4);
        gba_store(g, 0x040000dc, 16, 2);
        gba_store(g, 0x040000de, 0x8000 | mode << 5, 2);
        g->cpu.halted = true;
        CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
        CHECK_EQ(gba_data(g, 0x03000040, 2), mode == 1 ? 0x1111u : 0x1120u);
        CHECK_EQ(gba_data(g, 0x0300003e, 2), mode == 1 ? 0x1112u : 0u);
        CHECK_EQ(gba_data(g, 0x03000022, 2), mode == 1 ? 0x1120u : 0u);
    }
    /* LZ77: eight literals, then runs that repeat the last three bytes. */
    static const unsigned destinations[] = {0x02003ffe, 0x060001fe, 0x06017ff4, 0x0601fff4};
    for (unsigned q = 0; q < sizeof destinations / sizeof *destinations; q++) {
        unsigned to = destinations[q];
        begin(GBA_SRAM);
        unsigned at = 0x020001f0, size = 8 + 18 * 100;
        gba_store(g, at, 0x10 | size << 8, 4);
        at += 4;
        gba_store(g, at++, 0, 1);
        for (unsigned i = 0; i < 8; i++)
            gba_store(g, at++, 0x31 + 7 * i, 1);
        for (unsigned i = 0; i < 100; i++) {
            if (i % 8 == 0)
                gba_store(g, at++, 255, 1);
            gba_store(g, at++, 0xf0, 1);
            gba_store(g, at++, 2, 1);
        }
        g->cpu.r[0] = 0x020001f0;
        g->cpu.r[1] = to;
        g->penalty = 0;
        gba_swi(g, to >> 24 == 2 ? 0x11 : 0x12);
        for (unsigned i = 0; i < size; i++)
            CHECK_EQ(gba_data(g, to + i, 1), 0x31u + 7 * (i < 8 ? i : 5 + (i - 8) % 3));
        /* Its header, each byte of the stream, each byte of a run and, in RAM, each write. */
        unsigned stream = at - 0x020001f4, wait = to >> 24 == 2 ? 3 : 1;
        CHECK_EQ(g->penalty, 20 + 6 + 3 * stream + (size - 8) * wait + (wait == 3 ? 3 * size : 0));
    }
}
/* BX and writes to PC may stay in ARM IWRAM or cross the end of
 * the instruction window. Compare with stopping at each instruction. */
static void register_jump(void)
{
    static const uint32_t ops[] = {0xe12fff16, 0xe1a0f006, 0xe286f000};
    static const unsigned offsets[] = {4, 128, 32756, 32760};
    for (unsigned op = 0; op < 3; op++)
        for (unsigned i = 0; i < 4; i++)
            for (unsigned end = 1; end <= 6; end++) {
                gba_cpu_t expected = {0};
                unsigned elapsed = 0;
                for (unsigned pass = 0; pass < 2; pass++) {
                    begin(GBA_SRAM);
                    unsigned off = offsets[i];
                    g->cpu.pc = 0x03ff8000;
                    g->cpu.r[6] = g->cpu.pc + off;
                    wr32(g->iwram, ops[op]);
                    wr32(g->iwram + off, 0xe2877001); /* ADD r7, r7, #1 */
                    wr32(g->iwram + off + 4, 0xeafffffe);
                    g->stop = end;
                    do {
                        g->limit = pass ? end : g->cycles + 1;
                        gba_execute(g);
                    } while (g->limit && g->cycles < end && !g->error);
                    CHECK_EQ(g->error, GBA_OK);
                    if (!pass) {
                        expected = g->cpu;
                        elapsed = g->cycles;
                    } else {
                        CHECK_EQ(g->cycles, elapsed);
                        CHECK_EQ(g->cpu.pc, expected.pc);
                        CHECK_EQ(g->cpu.psr, expected.psr);
                        CHECK_EQ(g->cpu.data_bus, expected.data_bus);
                        CHECK_EQ(g->cpu.pipe_pc, expected.pipe_pc);
                        CHECK(!memcmp(g->cpu.r, expected.r, sizeof expected.r));
                    }
                }
            }
}
static void pipeline(void)
{
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
    /* STR overwrites the next word. An ARM7 has already fetched it. */
    g->cpu.pc = 0x06014000;
    g->cpu.r[0] = g->cpu.pc + 4;
    wr32(g->vram + 0x14000, 0xe5801000);
    wr32(g->vram + 0x14004, 0xe3a0202a);
    wr32(g->vram + 0x14008, 0xeafffffe);
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.r[2], 42);
    CHECK_EQ(rd32(g->vram + 0x14004), 0);
    /* The polling shortcut can wait on VCOUNT. It must not swallow a
     * decrement loop or skip over a display event. */
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
    g->cpu.pc = 0x03000000;
    g->cpu.psr |= THUMB;
    g->cpu.r[1] = 0x04000006;
    wr16(g->iwram, 0x8808);
    wr16(g->iwram + 2, 0x2807);
    wr16(g->iwram + 4, 0xd3fc);
    wr16(g->iwram + 6, 0xe7fe);
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.r[0], 7);
    CHECK_EQ(g->cpu.pc, 0x03000006);
}
/* Thumb code at the start of IWRAM, with the display and one frame of 160 lines. */
static void program_ram(const uint16_t *code, unsigned count)
{
    CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
    for (unsigned i = 0; i < count; i++)
        wr16(g->iwram + 2 * i, code[i]);
    g->cpu.pc = 0x03000000;
    g->cpu.psr |= THUMB;
    g->cpu.r[1] = 0x04000100;
    g->cpu.r[3] = 0x03001000;
}
/* Each pair must have exactly the same effect with an event between
 * the instructions as without one. A POP also pays its data clocks. */
static void pairs(void)
{
    static const uint16_t code[][2] = {
        {0x2800, 0xd002}, {0x2801, 0xd101}, {0x4288, 0xd202}, {0x2801, 0xd301},
        {0x0400, 0x0c01}, {0x0600, 0x1601}, {0xf000, 0xf803}, {0xbc01, 0x4700},
        {0x4508, 0xd000}, {0x4580, 0xd102}, {0x4288, 0xd001}, {0x4288, 0xd101},
        {0x4680, 0x4642}, {0x4408, 0x4641}, {0x4288, 0xd3ff}, {0x4288, 0xd0fe},
        {0x0040, 0x1840}, {0x0001, 0x1808}, {0x07c1, 0x1848}, {0x0040, 0x1a08},
    };
    for (unsigned i = 0; i < sizeof code / sizeof *code; i++)
        for (unsigned v = 0; v < 6; v++) {
            gba_cpu_t expected = {0};
            unsigned clocks = 0;
            for (unsigned split = 0; split < 2; split++) {
                program_ram(code[i], 2);
                REG(4) = v >= 3 ? 16 : 0;
                g->cpu.r[0] = v % 3 == 2 ? 0x1280ffff : v % 3;
                wr32(g->iwram + 0x7f00, 0x03000040 | (v & 1));
                unsigned cost1 = i == 7 ? 3 : 1;
                if (split) {
                    g->limit = cost1;
                    gba_execute(g);
                    CHECK_EQ(g->cpu.pc, 0x03000002);
                    CHECK_EQ(g->cycles, cost1);
                }
                g->limit = cost1 + 1;
                gba_execute(g);
                if (!split) {
                    expected = g->cpu;
                    clocks = g->cycles;
                } else {
                    CHECK_EQ(g->cpu.pc, expected.pc);
                    CHECK_EQ(g->cpu.psr, expected.psr);
                    CHECK_EQ(g->cpu.data_bus, expected.data_bus);
                    CHECK(!memcmp(g->cpu.r, expected.r, 15 * sizeof(uint32_t)));
                    CHECK_EQ(g->cycles, clocks);
                }
            }
        }
}
/* Stop just after the load or shift. On resumption the next instruction
 * must see the same flags and registers as in a single run. */
static void arm_pairs(void)
{
    static const uint32_t code[][2] = {
        {0xe1b020a2, 0x2a000001}, /* MOVS r2, r2, LSR #1 then BCS */
        {0xe1b020a2, 0x3a000001}, /* BCC */
        {0xe7531002, 0xe5e31001}, /* LDRB r1, [r3, -r2] then STRB r1, [r3, #1]! */
    };
    for (unsigned i = 0; i < 3; i++)
        for (unsigned x = 0; x < 4; x++) {
            gba_cpu_t expected = {0};
            unsigned clocks = 0;
            for (unsigned split = 0; split < 2; split++) {
                CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, NULL), GBA_OK);
                wr32(g->iwram, code[i][0]);
                wr32(g->iwram + 4, code[i][1]);
                g->cpu.pc = 0x03000000;
                g->cpu.r[2] = x;
                g->cpu.r[3] = 0x03001000;
                g->iwram[0x1000 - x] = 0x84;
                unsigned first = i == 2 ? 3 : 1;
                if (split) {
                    g->limit = first;
                    gba_execute(g);
                    CHECK_EQ(g->cpu.pc, 0x03000004);
                    CHECK_EQ(g->cycles, first);
                    CHECK_EQ(g->iwram[0x1001], 0);
                }
                g->limit = first + 1;
                gba_execute(g);
                CHECK_EQ(g->error, GBA_OK);
                if (i == 2) {
                    CHECK_EQ(g->iwram[0x1001], 0x84);
                    CHECK_EQ(g->cpu.r[3], 0x03001001);
                } else {
                    CHECK_EQ(g->cpu.r[2], x >> 1);
                    CHECK_EQ(g->cpu.pc, (x & 1) != i ? 0x03000010 : 0x03000008);
                }
                if (!split) {
                    expected = g->cpu;
                    clocks = g->cycles;
                } else {
                    CHECK_EQ(g->cycles, clocks);
                    CHECK_EQ(g->cpu.psr, expected.psr);
                    CHECK_EQ(g->cpu.data_bus, expected.data_bus);
                    CHECK(!memcmp(g->cpu.r, expected.r, sizeof expected.r));
                }
            }
        }
}
/* Interrupt writes have to stop the interpreter before the next
 * instruction. The bus path is also used when watching a wait loop. */
static void irq_io(void)
{
    static const uint16_t code[] = {0x8008, 0x880a}; /* STRH r0, [r1] then LDRH r2, [r1] */
    static const unsigned offsets[] = {0x200, 0x202, 0x208};
    static const unsigned expected[] = {0x35, 0xca, 1};
    for (unsigned i = 0; i < 3; i++)
        for (unsigned watch = 0; watch < 2; watch++) {
            program_ram(code, 2);
            REG(offsets[i]) = 0xff;
            g->cpu.r[0] = 0x35;
            g->cpu.r[1] = 0x04000000 + offsets[i];
            g->loop.watch = watch;
            g->limit = 50;
            gba_execute(g);
            CHECK_EQ(g->cpu.pc, 0x03000002);
            CHECK_EQ(g->cycles, 2);
            CHECK_EQ(REG(offsets[i]), expected[i]);
            g->limit = 3;
            gba_execute(g);
            CHECK_EQ(g->cpu.r[2], expected[i]);
            CHECK_EQ(g->cycles, 5);
            CHECK_EQ(g->loop.looks, i < 2);
        }
}
static void poll_keys(void)
{
    static const uint16_t code[] = {0x880a}; /* LDRH r2, [r1] */
    static const unsigned pending[] = {1, GBA_WAIT, 256, ~0u};
    for (unsigned i = 0; i < 4; i++) {
        program_ram(code, 1);
        g->cpu.r[1] = 0x04000130;
        g->loop.left = pending[i];
        REG(0x130) = 0x3fe;
        g->limit = 1;
        gba_execute(g);
        CHECK_EQ(g->cpu.r[2], 0x3fe);
        CHECK_EQ(g->cycles, 3);
        CHECK_EQ(g->loop.left, i == 2 ? GBA_WAIT : pending[i]);
        CHECK(!g->loop.watch && !g->loop.asleep);
    }
}
/* Compare an IWRAM mode switch with the same code stopped after each
 * instruction, including the user-mode case and a banked FIQ register. */
static void mode_switch(void)
{
    for (unsigned variant = 0; variant < 8; variant++)
        for (unsigned end = 1; end <= 5; end++) {
            gba_cpu_t expected = {0};
            unsigned elapsed = 0;
            for (unsigned pass = 0; pass < 2; pass++) {
                begin(GBA_SRAM);
                word_t *p = (word_t *)g->iwram;
                unsigned k = variant & 1 ? 12 : 0, pair = k << 16 | k << 12;
                p[0] = 0xe10f0000 | (k << 12);
                p[1] = 0xe3c000df | pair;
                p[2] = 0xe3800000 | pair | (variant & 2 ? 17 : 31);
                p[3] = 0xe129f000 | k;
                p[4] = 0xeafffffe;
                g->cpu.pc = 0x03000000;
                g->cpu.psr = NEG | CARRY | OVER | DISABLE | (variant & 4 ? 16 : 18);
                g->cpu.fiq[4] = 0x12345678;
                g->stop = end;
                do {
                    g->limit = pass ? end : g->cycles + 1;
                    gba_execute(g);
                } while (g->limit && g->cycles < end && !g->error);
                CHECK_EQ(g->error, GBA_OK);
                if (!pass) {
                    expected = g->cpu;
                    elapsed = g->cycles;
                } else {
                    CHECK_EQ(g->cycles, elapsed);
                    CHECK_EQ(g->cpu.pc, expected.pc);
                    CHECK_EQ(g->cpu.psr, expected.psr);
                    CHECK(!memcmp(g->cpu.r, expected.r, sizeof expected.r));
                    CHECK(!memcmp(g->cpu.bank, expected.bank, sizeof expected.bank));
                    CHECK(!memcmp(g->cpu.fiq, expected.fiq, sizeof expected.fiq));
                }
            }
        }
}
/* Stop before and after each possible HBlank dispatch deadline.
 * A one-clock slice executes a single instruction even for a slow bus.
 * Change the mask, instruction or stack to exercise the general path. */
static void check_dispatch(void)
{
    for (unsigned variant = 0; variant < 24; variant++)
        for (unsigned end = 15; end < 34; end++) {
            gba_cpu_t expected = {0};
            uint8_t stack[16];
            unsigned elapsed = 0, pending = 0;
            for (unsigned pass = 0; pass < 2; pass++) {
                begin(GBA_SRAM);
                word_t *p = (word_t *)g->iwram;
                if (variant & 1) {
                    *p++ = 0xe59f30f8; /* LDR r3, [pc, #248] */
                    wr32(g->iwram + 256, 0x04000200);
                } else {
                    *p++ = 0xe3a03301;
                    *p++ = 0xe2833c02;
                }
                *p++ = 0xe5932000;
                *p++ = 0xe1a01802;
                *p++ = 0xe1a01821;
                *p++ = 0xe14f0000;
                *p++ = 0xe92d400b;
                *p++ = 0xe0021822;
                if (variant & 2) {
                    *p++ = 0xe2110a02;
                    *p++ = 0x1afffffe;
                }
                *p++ = 0xe3a02000;
                *p++ = 0xe2110001;
                *p++ = 0x1a000007;
                *p++ = variant / 4 == 2 ? 0xe2822008 : 0xe2822004;
                *p++ = 0xe2110002;
                *p++ = 0x1a000002;
                p[3] = variant / 4 == 5 ? 0xe1a00000 : 0xe1c300b2; /* STRH r0 to IF */
                REG(0x200) = 0x2003;
                REG(0x202) = variant / 4 == 1 ? 3 : 2;
                g->cpu.pc = 0x03000000;
                g->cpu.psr = CARRY | OVER | NEG | DISABLE | 18;
                g->cpu.spsr[2] = 31 | THUMB;
                unsigned at = variant / 4 == 3 ? 0 : 0x7100;
                g->cpu.r[13] = 0x03000010 + at;
                g->cpu.r[14] = 0x138;
                g->loop.watch = variant / 4 == 4;
                g->stop = end;
                do {
                    g->limit = pass ? end : g->cycles + 1;
                    gba_execute(g);
                } while (g->limit && g->cycles < end && !g->error);
                CHECK_EQ(g->error, GBA_OK);
                if (!pass) {
                    expected = g->cpu;
                    memcpy(stack, g->iwram + at, sizeof stack);
                    elapsed = g->cycles;
                    pending = REG(0x202);
                } else {
                    CHECK_EQ(g->cycles, elapsed);
                    CHECK_EQ(REG(0x202), pending);
                    CHECK_EQ(g->cpu.pipe_pc, expected.pipe_pc);
                    if (expected.pipe_pc) {
                        CHECK_EQ(g->cpu.r[15], expected.r[15]);
                        CHECK(!memcmp(g->cpu.pipe, expected.pipe, sizeof expected.pipe));
                    }
                    CHECK_EQ(g->cpu.pc, expected.pc);
                    CHECK_EQ(g->cpu.psr, expected.psr);
                    CHECK_EQ(g->cpu.data_bus, expected.data_bus);
                    CHECK(!memcmp(g->cpu.r, expected.r, 15 * sizeof(uint32_t)));
                    CHECK(!memcmp(stack, g->iwram + at, sizeof stack));
                }
            }
        }
}
static void irq_stack_test(void)
{
    /* A plain stack and a save whose six words lie on two pages. */
    for (unsigned i = 0; i < 2; i++) {
        unsigned top = i ? 0x03007e08 : 0x03007fa0;
        begin(GBA_SRAM);
        g->cpu.bank[2][0] = top;
        g->cpu.pc = 0x0800000a;
        g->cpu.psr |= THUMB | CARRY;
        g->cpu.r[0] = 123;
        g->cpu.r[12] = 456;
        wr32(g->iwram + 0x7ffc, 0x138);
        gba_irq(g);
        CHECK_EQ(g->penalty, 18);
        CHECK_EQ(g->cpu.r[13], top - 24);
        CHECK_EQ(gba_data(g, top - 24, 4), 123);
        CHECK_EQ(gba_data(g, top - 8, 4), 456);
        CHECK_EQ(gba_data(g, top - 4, 4), 0x0800000e);
        g->cpu.r[12] = 0;
        g->limit = 1;
        gba_execute(g);
        CHECK_EQ(g->cpu.pc, 0x0800000a);
        CHECK_EQ(g->cpu.psr, 31 | THUMB | CARRY);
        CHECK_EQ(g->cpu.r[0], 123);
        CHECK_EQ(g->cpu.r[12], 456);
        CHECK_EQ(g->cpu.bank[2][0], top);
        CHECK_EQ(g->cycles, 22);
    }
}
static unsigned drawn_rows, target_kind;
static void check_row(void *user, unsigned y, const uint16_t *p)
{
    (void)user;
    CHECK_EQ(y, drawn_rows);
    drawn_rows++;
    unsigned expected = target_kind ? (y & 1 ? 32767 : 0) : y;
    for (unsigned x = 0; x < 240; x++)
        CHECK_EQ(p[x], expected);
}
static unsigned checks;
static bool visible(void)
{
    CHECK_EQ(g->line, 0);
    return ++checks == 1;
}

static void raster(void)
{
    /* HBlank DMA changes the backdrop, then the forced blank bit.
     * Palette writes have to drain the queue. Register writes need not. */
    gba_rows_t rows;
    for (target_kind = 0; target_kind < 2; target_kind++) {
        begin(GBA_SRAM);
        g->rows = &rows;
        REG(4) |= 16;
        g->cpu.halted = true;
        REG(0) = 0;
        for (unsigned i = 0; i < 160; i++)
            wr16(g->iwram + 2 * i, target_kind ? ((i + 1) & 1) * 128 : i + 1);
        gba_store(g, 0x040000b0, 0x03000000, 4);
        gba_store(g, 0x040000b4, target_kind ? 0x04000000 : 0x05000000, 4);
        gba_store(g, 0x040000b8, 0xa2400001, 4);
        drawn_rows = checks = 0;
        g->video_ready = visible;
        CHECK_EQ(gba_frame(g, 0, check_row), GBA_OK);
        CHECK_EQ(checks, 1);
        CHECK_EQ(g->queued, 0);
        CHECK_EQ(drawn_rows, 160);
        CHECK_EQ(g->line, 160);
        CHECK_EQ(REG(0), 0);
        CHECK_EQ(g->palette[0], target_kind ? 0 : 160);
        /* Declining a picture must still sample the keys and run to
         * VBlank. A frame without video never calls the hook. */
        drawn_rows = 0;
        CHECK_EQ(gba_frame(g, 1, check_row), GBA_OK);
        CHECK_EQ(checks, 2);
        CHECK_EQ(drawn_rows, 0);
        CHECK_EQ(g->queued, 0);
        CHECK_EQ(g->line, 160);
        CHECK_EQ(REG(0x130), 1022);
        CHECK_EQ(gba_frame(g, 2, NULL), GBA_OK);
        CHECK_EQ(checks, 2);
        CHECK_EQ(REG(0x130), 1021);
        g->video_ready = NULL;
        g->rows = NULL;
    }
}
/* A Thumb store to an already linked video page has to render the
 * pending row with the old palette before writing either halfword. */
static void video_store(void)
{
    static const uint16_t code[] = {0x8008}; /* STRH r0, [r1] */
    gba_rows_t rows = {0};
    program_ram(code, 1);
    REG(4) = 16;
    g->cpu.r[0] = 37;
    g->cpu.r[1] = 0x05000000;
    CHECK(gba_link(g, g->cpu.r[1], true));
    g->rows = &rows;
    g->queued = 1;
    g->line = 1;
    rows.out = check_row;
    target_kind = drawn_rows = 0;
    g->limit = 1;
    gba_execute(g);
    CHECK_EQ(drawn_rows, 1);
    CHECK_EQ(g->queued, 0);
    CHECK_EQ(g->line, 1);
    CHECK_EQ(REG(0), 128);
    CHECK_EQ(REG(4), 16);
    CHECK_EQ(g->palette[0], 37);
    g->rows = NULL;
}
static void multiply(void)
{
    for (unsigned irq = 0; irq < 2; irq++) {
        begin(GBA_SRAM);
        REG(4) = irq << 4;
        g->cpu.pc = 0x03000000;
        g->cpu.r[0] = 0x80000002;
        g->cpu.r[1] = 3;
        g->cpu.r[2] = 5;
        g->cpu.psr |= CARRY | OVER;
        wr32(g->iwram, 0xe0232190);     /* MLA r3, r0, r1, r2 */
        wr32(g->iwram + 4, 0xe0140190); /* MULS r4, r0, r1 */
        g->limit = 3;
        gba_execute(g);
        CHECK_EQ(g->cpu.r[3], 0x8000000b);
        CHECK_EQ(g->cpu.psr, 31 | CARRY | OVER);
        CHECK_EQ(g->cpu.pc, 0x03000004);
        g->limit = 6;
        gba_execute(g);
        CHECK_EQ(g->cpu.r[4], 0x80000006);
        CHECK_EQ(g->cpu.psr, 31 | NEG | CARRY | OVER);
        CHECK_EQ(g->cycles, 6);
    }
}
static void events(void)
{
    /* STR r0 starts timer 0, which counts from that instruction on: two clocks of the
     * store and five of the others until LDRH r2 begins. */
    static const uint16_t timer[] = {0x6008, 0x1c24, 0x1c24, 0x1c24, 0x1c24,
                                     0x1c24, 0x880a, 0xe7fe};
    program_ram(timer, 8);
    g->cpu.r[0] = 0x00800000;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.r[2], 7);
    CHECK_EQ(g->cpu.pc, 0x0300000e);
    CHECK_EQ(gba_read(g, 0x04000100, 2), (160 * 1232 + g->cycles) & 65535);

    /* It waits for a flag with a running timer: LDRH, CMP, BEQ of 7 clocks. The interrupt
     * of the timer after 50,000 clocks sets the flag, then the loop ends. */
    static const uint16_t wait[] = {0x6008, 0x8818, 0x2800, 0xd0fc, 0x8821, 0xe7fe};
    program_ram(wait, 6);
    g->cpu.r[0] = 0x00c00000 | (65536 - 50000);
    g->cpu.r[4] = 0x04000100;
    wr32(g->iwram + 0x7ffc, 0x03000200);
    static const uint32_t handler[] = {
        0xe3a03403, 0xe2833a01, /* r3 = 0x03001000, the flag */
        0xe2800c02, 0xe3a02008, 0xe1c020b2, /* 8 to IF at r0 + 0x202 */
        0xe3a02001, 0xe1c320b0, /* 1 to the flag */
        0xe12fff1e};
    memcpy(g->iwram + 0x200, handler, sizeof handler);
    gba_write(g, 0x04000200, 8, 2);
    gba_write(g, 0x04000208, 1, 2);
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.pc, 0x0300000a);
    CHECK_EQ(g->cpu.r[0], 1);
    unsigned late = g->cpu.r[1] - (65536 - 50000);
    CHECK_EQ(late, 60);

    /* The same with two calls that leave different words in the same place of the stack.
     * Two timer interrupts come: the first round after one starts anywhere. */
    static const uint16_t calls[] = {0x6008, 0xf000, 0xf807, 0xf000, 0xf807, 0x8818, 0x2800,
                                     0xd0f8, 0x8821, 0xe7fe, 0xb508, 0xbd08, 0xb504, 0xbd04};
    program_ram(calls, 14);
    g->cpu.r[0] = 0x00c00000 | (65536 - 30001);
    g->cpu.r[4] = 0x04000100;
    wr32(g->iwram + 0x7ffc, 0x03000200);
    static const uint32_t second[] = {
        0xe3a03403, 0xe2833a01, 0xe2800c02, 0xe3a02008, 0xe1c020b2, /* as before */
        0xe5932004, 0xe5832000, 0xe3a02001, 0xe5832004, /* the flag is set the second time */
        0xe12fff1e};
    memcpy(g->iwram + 0x200, second, sizeof second);
    gba_write(g, 0x04000200, 8, 2);
    gba_write(g, 0x04000208, 1, 2);
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.pc, 0x03000012);
    late = g->cpu.r[1] - (65536 - 30001);
    CHECK_EQ(late, 73);
    /* And one that waits for a line. The timer tells when it saw it. */
    static const uint16_t line[] = {0x6008, 0xf000, 0xf807, 0xf000, 0xf807, 0x8828, 0x2864,
                                    0xd1f8, 0x8821, 0xe7fe, 0xb508, 0xbd08, 0xb504, 0xbd04};
    program_ram(line, 14);
    g->cpu.r[0] = 0x00800000;
    g->cpu.r[4] = 0x04000100;
    g->cpu.r[5] = 0x04000006;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.pc, 0x03000012);
    late = g->cpu.r[1] - (100 * 1232 - 65536);
    CHECK_EQ(late, 22);

    /* The same loop with a counter in it must not be skipped: 8 clocks a round. */
    static const uint16_t count[] = {0x3201, 0x8818, 0x2800, 0xd0fb};
    program_ram(count, 4);
    g->timers = 0;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.r[2], 160 * 1232 / 8);
    /* Nor one that reads a timer: it leaves when the count passes 40,000. */
    static const uint16_t poll[] = {0x6008, 0x880a, 0x42a2, 0xd3fc, 0xe7fe};
    program_ram(poll, 5);
    g->cpu.r[0] = 0x00800000;
    g->cpu.r[4] = 40000;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.pc, 0x03000008);
    CHECK(g->cpu.r[2] >= 40000 && g->cpu.r[2] < 40007);

    /* Also when every round leaves the same registers: LSRS keeps bit 15 alone. */
    static const uint16_t bit[] = {0x6008, 0x880a, 0x0bd2, 0xd0fc, 0x880d, 0xe7fe};
    program_ram(bit, 6);
    g->cpu.r[0] = 0x00800000;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK(g->cpu.r[5] >= 32768 && g->cpu.r[5] < 32768 + 14);
    /* Nor one that counts in memory, where the registers are the same too. */
    static const uint16_t memory[] = {0x8818, 0x4440, 0x8018, 0x0b00, 0xd0fa, 0xe7fe};
    program_ram(memory, 6);
    g->cpu.r[8] = 1;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.pc, 0x0300000a);
    CHECK_EQ(rd16(g->iwram + 0x1000), 4096);
    /* The same with POP and PUSH. */
    static const uint16_t stack[] = {0xbc01, 0x4440, 0xb401, 0x0b00, 0xd0fa, 0xe7fe};
    program_ram(stack, 6);
    g->cpu.r[8] = 1;
    g->cpu.r[13] = 0x03001000;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.pc, 0x0300000a);
    CHECK_EQ(rd16(g->iwram + 0x1000), 4096);
    /* A timer that is stopped keeps its count. */
    static const uint16_t stop[] = {0x6008, 0x1c24, 0x1c24, 0x1c24, 0x804e,
                                    0x1c24, 0x1c24, 0x880a, 0xe7fe};
    program_ram(stop, 9);
    g->cpu.r[0] = 0x00800000;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.r[2], 5);

    /* A store two instructions ahead comes too late, one three ahead does not. */
    static const uint16_t change[] = {0x8022, 0x8062, 0x2001, 0x2501, 0x2601, 0xe7fe};
    program_ram(change, 6);
    g->cpu.r[2] = 0x2700;
    g->cpu.r[4] = 0x03000004;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.r[0], 1);
    CHECK_EQ(g->cpu.r[5], 1);
    program_ram(change, 6);
    g->cpu.r[2] = 0x2700;
    g->cpu.r[4] = 0x03000006;
    CHECK_EQ(gba_frame(g, 0, NULL), GBA_OK);
    CHECK_EQ(g->cpu.r[5], 0);
    CHECK_EQ(g->cpu.r[6], 0);
}
static uint32_t dice(void)
{
    static uint32_t v = 1;
    v ^= v << 13;
    v ^= v >> 17;
    return v ^= v << 5;
}
/* Reference each five-bit channel separately, including the ignored
 * high bit and the saturation endpoints of the brightness factors. */
static void fades(void)
{
    begin(GBA_SRAM);
    REG(0) = 3 | (1 << 10);
    REG(0x20) = 256;
    REG(0x24) = 0;
    g->line = g->ref[0] = g->ref[1] = 0;
    for (unsigned x = 0; x < 240; x++)
        wr16(g->vram + x * 2, (x * 8191) ^ 0xf369);
    for (unsigned kind = 1; kind <= 3; kind++)
        for (unsigned k = 0; k <= 31; k++) {
            REG(0x50) = (kind << 6) | 4 | (32 << 8);
            REG(0x52) = 16 + (k & 15);
            REG(0x54) = k;
            unsigned fade = k > 16 ? 16 : k;
            uint16_t expected[240];
            for (unsigned x = 0; x < 240; x++) {
                unsigned c = rd16(g->vram + x * 2);
                expected[x] = 0;
                for (unsigned shift = 0; shift < 15; shift += 5) {
                    unsigned channel = (c >> shift) & 31;
                    if (kind == 2)
                        channel += ((31 - channel) * fade) >> 4;
                    if (kind == 3)
                        channel -= (channel * fade) >> 4;
                    expected[x] |= channel << shift;
                }
            }
            hash = 0;
            capture(NULL, 0, expected);
            uint32_t want = hash;
            hash = 0;
            gba_render(g, capture);
            CHECK_EQ(hash, want);
        }
}

/* Rows of solid tiles with two palettes. Include flipped tiles,
 * odd and even starting pixels, clipped ends and alpha blending. */
static void solid_tiles(void)
{
    begin(GBA_SRAM);
    REG(0) = 1 << 8;
    REG(8) = 1 << 8;
    g->line = 0;
    g->palette[0] = 16;
    g->palette[3] = 0x8004;
    g->palette[19] = 12;
    wr32(g->vram, 0x33333333);
    for (unsigned i = 0; i < 32; i++)
        wr16(g->vram + 2048 + i * 2, ((i & 1) << 12) | ((i & 2) << 9));
    for (unsigned blend = 0; blend < 2; blend++)
        for (unsigned off = 0; off < 8; off++) {
            REG(0x10) = off;
            REG(0x50) = blend ? 0x2041 : 0;
            REG(0x52) = 0x0808;
            uint16_t expected[240];
            for (unsigned x = 0; x < 240; x++) {
                unsigned c = (x + off) & 8 ? 12 : 4;
                expected[x] = blend ? (c + 16) / 2 : c;
            }
            hash = 0;
            capture(NULL, 0, expected);
            uint32_t want = hash;
            hash = 0;
            gba_render(g, capture);
            CHECK_EQ(hash, want);
        }
}

/* Transparent tile runs cross a 32-column boundary. The last map
 * block wraps to VRAM offset zero, while a narrow map repeats itself.
 * Cover both horizontal scroll directions and a clipped OBJ layer. */
static void wrapped_tiles(void)
{
    begin(GBA_SRAM);
    g->line = 0;
    REG(0) = 0x3100;
    REG(0x40) = (18 << 8) | 212;
    REG(0x44) = 1;
    REG(0x48) = 17;
    REG(0x4a) = 1;
    g->palette[0] = 9;
    g->palette[1] = 3;
    g->palette[17] = 6;
    g->palette[257] = 24;
    g->palette[258] = 25;
    wr32(g->vram + 16384 + 28, 0x11111111);
    for (unsigned m = 0; m < 2; m++) {
        unsigned base = m ? 0 : 31 * 2048;
        for (unsigned i = 0; i < 32; i++) {
            unsigned flip = (i == 0 || i == 29) ? 2048 : 0;
            wr16(g->vram + base + 2 * i, flip | (m << 12) | ((i & 1) << 10));
        }
    }
    wr32(g->vram + 65536, 0x21111111);
    for (unsigned i = 0; i < 128; i++) {
        g->oam[4 * i] = i < 4 ? 0 : 512;
        g->oam[4 * i + 1] = (16 + 64 * i) | ((i & 1) << 12);
        g->oam[4 * i + 2] = (i & 3) << 10;
    }
    for (unsigned wide = 0; wide < 2; wide++) {
        REG(8) = (wide << 14) | (31 << 8) | 4 | 3;
        for (unsigned off = 0; off < 512; off++) {
            REG(0x10) = off;
            uint16_t expected[240];
            for (unsigned x = 0; x < 240; x++) {
                unsigned i = (x + off) >> 3;
                unsigned c = wide && (i & 32) ? 6 : 3;
                expected[x] = (i % 32 == 0 || i % 32 == 29) ? c : 9;
                if (x >= 18 && x < 212 && (x - 16) % 64 < 8)
                    expected[x] = 24 + (x % 8 == ((x / 64) & 1 ? 0 : 7));
            }
            hash = 0;
            capture(NULL, 0, expected);
            uint32_t want = hash;
            hash = 0;
            gba_render(g, capture);
            CHECK_EQ(hash, want);
        }
    }
}

/* Half speed and reverse scaling. The left edge can start outside
 * the bitmap. Index zero leaves the backdrop visible. */
static void scaled_bitmap(void)
{
    begin(GBA_SRAM);
    g->line = 0;
    REG(0) = 4 | (1 << 10);
    g->ref[1] = 9 << 8;
    REG(0x24) = 0;
    for (unsigned i = 0; i < 256; i++)
        g->palette[i] = 0x8000 | (5 + i);
    for (unsigned page = 0; page < 2; page++) {
        REG(0) = 4 | (page << 4) | (1 << 10);
        uint8_t *row = g->vram + page * 40960 + 9 * 240;
        for (unsigned x = 0; x < 240; x++)
            row[x] = x % 9 ? x + page : 0;
        for (int step = -512; step <= 512; step += 64) {
            REG(0x20) = step;
            int first = step < 0 ? 249 : -10;
            g->ref[0] = first * 256;
            uint16_t expected[240];
            for (int x = 0; x < 240; x++) {
                int pos = first * 256 + step * x;
                expected[x] = 5 + (pos < 0 || pos >= 240 * 256 ? 0 : row[pos / 256]);
            }
            hash = 0;
            capture(NULL, 0, expected);
            uint32_t want = hash;
            hash = 0;
            gba_render(g, capture);
            CHECK_EQ(hash, want);
        }
    }
}

/* A change to an undivided clock keeps ticks already accumulated.
 * The next enabled timer may be separated from it by an inactive one. */
static void timer_change(void)
{
    begin(GBA_SRAM);
    g->cycles = g->timed = 0;
    gba_io(g, 0x100, 0xfff0, 0xffff);
    gba_io(g, 0x102, 129, 0xffff);
    gba_io(g, 0x108, 0xff00, 0xffff);
    gba_io(g, 0x10a, 192, 0xffff);
    g->cycles = 15;
    gba_sync(g);
    CHECK_EQ(g->ticks[0], 15);
    gba_io(g, 0x102, 128, 0xffff);
    g->cycles = 19;
    gba_sync(g);
    CHECK_EQ(g->ticks[0], 0);
    CHECK_EQ(REG(0x100), 0xfff3);
    CHECK_EQ(REG(0x108), 0xff13);
    CHECK_EQ(REG(0x202) & 32, 0);
    g->cycles = 256;
    gba_sync(g);
    CHECK_EQ(REG(0x108), 0xff00);
    CHECK_EQ(REG(0x202) & 32, 32);
}

/* Lines of scenes made up at random: tiles, sprites, windows, mosaic and blending in
 * all modes. The hash is that of the renderer that worked dot by dot. */
static void scenes(void)
{
    begin(GBA_SRAM);
    hash = 2166136261u;
    for (unsigned n = 0; n < 6000; n++) {
        if (n % 60 == 0)
            for (unsigned i = 0; i < sizeof g->vram; i += 4)
                wr32(g->vram + i, dice() % 4 < n / 60 % 4 ? 0 : dice() & (i & 64 ? ~0u : 0x0f0f00ffu));
        if (n % 60 == 0)
            for (unsigned i = 0; i < 512; i++)
                g->palette[i] = dice();
        g->line = dice() % 160;
        if (n % 6 == 0)
            for (unsigned i = 0; i < 512; i++) {
                uint32_t v = dice();
                g->oam[i] = i % 4 == 3 ? (int)(v % 1024) - 512 : (int)v;
                if (i % 4 == 0 && v >> 31)
                    g->oam[i] = (v & 0xf800) | ((g->line - (v >> 24) % 64) & 255);
            }
        for (unsigned i = 0; i < 48; i++)
            g->io[i] = dice();
        unsigned kind = dice();
        REG(0) = (REG(0) & (kind & 1 ? 0xff78 : 0x1f78)) | (kind & 2 ? 0 : (kind >> 8) & 7);
        if (kind & 4)
            REG(0x4c) = 0;
        if (kind & 8)
            REG(0x50) = 0;
        if (kind & 16)
            REG(0x20) = 256, REG(0x24) = 0;
        for (unsigned i = 0; i < 4; i++)
            g->ref[i] = (int32_t)dice() >> (kind & 32 ? 4 : 15);
        uint32_t initial = hash;
        gba_render(g, capture);
        uint32_t expected = hash;
        hash = initial;
        /* Compare each line with and without the batch filter. Include
         * every offset into a batch without changing the random stream. */
        uint8_t list[129];
        unsigned offset = n % GBA_ROWS;
        unsigned first = offset < g->line ? g->line - offset : 0;
        gba_objects(g, list, first, GBA_ROWS);
        gba_render_list(g, capture, list);
        CHECK_EQ(hash, expected);
    }
    CHECK_EQ(hash, 2675162056u);
}
/* Give the app the same input at the same emulated frames. A late display
 * call must deliver exactly the picture of the last frame, even after a tap
 * that has already been released. */
static void *session;
static void capture_open(void *app, int64_t now)
{
    session = app;
    app_gba.open(app, now);
}
static uint32_t paced(unsigned batch, bool every)
{
    enum { PERIOD = 16743 };
    static uint16_t pixels[GFX_W * GFX_ROWS];
    gfx_surface_t surface;
    gfx_surface_init(&surface, pixels, GFX_W, GFX_ROWS, GFX_RGB565);
    memset(pixels, 0, sizeof pixels);
    os_app_t test = app_gba;
    test.open = capture_open;
    uint8_t all = every;
    os_save("all_frames", &all, 1);
    stage_open(&test);
    int64_t now = stage_now();
    os_key_t enter = {.code = OS_KEY_ENTER, .kind = OS_PRESS};
    CHECK(app_gba.key(session, &enter, now));
    int64_t next = now;
    for (int i = 0; i < 5 && next == now; i++)
        next = app_gba.draw(session, &surface, now);
    CHECK_EQ(next, now + PERIOD);
    uint32_t sum = 2166136261u;
    for (unsigned i = 0; i < 10; i++) {
        if (i == 2) {
            CHECK(app_gba.key(session, &enter, next));
            enter.kind = OS_RELEASE;
            CHECK(app_gba.key(session, &enter, next));
        }
        for (unsigned n = 0; n < 5;) {
            unsigned steps = 5 - n < batch ? 5 - n : batch;
            now = next + (steps - 1) * PERIOD;
            next = app_gba.draw(session, &surface, now);
            if (!every)
                for (unsigned j = 1; j < steps; j++) {
                    CHECK_EQ(next, now + 1);
                    next = app_gba.draw(session, &surface, now);
                }
            CHECK_EQ(next, now + PERIOD);
            n += steps;
        }
        for (unsigned x = 0; x < GFX_W * GFX_H; x++)
            sum = (sum ^ pixels[x]) * 16777619u;
    }
    stage_close();
    return sum;
}
static void pacing(void)
{
    stage_card_in(false);
    uint32_t normal = paced(1, false);
    CHECK_EQ(normal, 0xc4cd326eu); /* Bilinear output of 0.1.4. */
    CHECK_EQ(paced(2, false), normal);
    CHECK_EQ(paced(3, false), normal);
    CHECK_EQ(paced(5, false), normal);
    CHECK_EQ(paced(2, true), normal);
    CHECK(paced(5, true) != normal);
    os_forget("all_frames");
    stage_card_in(true);
}
static void press(unsigned code)
{
    stage_press(code, 0);
}
static void start(void)
{
    press(OS_KEY_ENTER);
    stage_wait(260);
}
static void leave(void)
{
    press(OS_KEY_ESC);
    press(OS_KEY_UP);
    start();
}
static const char *opened(machine_t *m, const char *name)
{
    const char *error = gba_open(m, name);
    for (int i = 0; !error && !m->ready && i < 200; i++)
        error = gba_load(m);
    return error;
}
/* A cartridge that programs one byte of its save chip, then stops on an
 * instruction that nothing knows. The mark lies across two of the app's reads. */
static uint8_t big[600 * 1024];
static void cartridge_with(const char *mark, unsigned at)
{
    static const uint32_t code[] = {
        0xe59f0028, /* ldr r0, =0x0e005555 */
        0xe59f1028, /* ldr r1, =0x0e002aaa */
        0xe3a020aa, 0xe5c02000, 0xe3a02055, 0xe5c12000, 0xe3a020a0, 0xe5c02000,
        0xe59f0010, /* ldr r0, =0x0e009234 */
        0xe3a02042, 0xe5c02000,
        0xee000000, /* a coprocessor */
        0x0e005555, 0x0e002aaa, 0x0e009234};
    memset(big, 0, sizeof big);
    big[0xb2] = 0x96;
    wr32(big, 0xea00002e);
    for (unsigned i = 0; i < sizeof code / sizeof *code; i++)
        wr32(big + 192 + 4 * i, code[i]);
    strcpy((char *)big + at, mark);
    stage_bytes("/gba/Chip.gba", big, sizeof big);
}
static void chips(void)
{
    static const struct {
        const char *mark;
        unsigned at, bytes;
        gba_chip_t chip;
    } want[] = {{"FLASH_V126", 0x8000 - 8, 65536, GBA_FLASH64},
                {"FLASH512_V131", 0x48000 - 4, 65536, GBA_FLASH64},
                {"FLASH1M_V103", sizeof big - 16, 131072, GBA_FLASH128},
                {"EEPROM_V122", 0x3fffc, 8192, GBA_EEPROM},
                {"SRAM_V113", 0x40000, 32768, GBA_SRAM},
                {"SRAM_F_V102", 0x300, 32768, GBA_SRAM},
                {"FLASH_VAR", 0x300, 32768, GBA_SRAM}};
    stage_card_in(true);
    stage_open(&app_gba);
    machine_t m;
    size_t n;
    for (unsigned i = 0; i < sizeof want / sizeof *want; i++) {
        os_forget("chips");
        cartridge_with(want[i].mark, want[i].at);
        CHECK(!opened(&m, "Chip.gba"));
        CHECK_EQ(m.chip, want[i].chip);
        CHECK_EQ(gba_chip_bytes(m.gba), want[i].bytes);
        gba_close(&m);
        /* The second time nothing is searched. */
        CHECK(!opened(&m, "Chip.gba") && !m.searched);
        CHECK_EQ(m.chip, want[i].chip);
        gba_close(&m);
    }
    stage_close();
    /* A game that stops keeps its save, here the first one it made. */
    cartridge_with("FLASH_V126", 0x7fff8);
    os_forget("chips");
    os_save("last", "Chip.gba", sizeof "Chip.gba");
    /* With a full card both failures are on the screen, and the save can wait. */
    stage_card_space(8);
    stage_open(&app_gba);
    stage_wait(100);
    start();
    CHECK(stage_picture("stopped-unsaved"));
    CHECK(stage_file_bytes("/gba/Chip.gba.sav", &n) && !n);
    stage_card_space(1 << 20);
    start();
    CHECK(stage_file_bytes("/gba/Chip.gba.sav", &n) && n == 65536);
    stage_close();
    stage_open(&app_gba);
    stage_wait(100);
    start();
    CHECK(stage_picture("stopped"));
    const uint8_t *save = stage_file_bytes("/gba/Chip.gba.sav", &n);
    CHECK(save && n == 65536 && save[0x9234] == 0x42 && save[0x9235] == 255);
    /* It loads again. Files of another size are refused. 32 KiB
     * come from 0.1.0, which could not save in Flash: they count as empty and stay. */
    CHECK(!opened(&m, "Chip.gba"));
    CHECK_EQ(gba_read(m.gba, 0x0e009234, 1), 0x42);
    gba_close(&m);
    /* A save that failed can leave an empty file, which must not stop the next start. */
    stage_bytes("/gba/Chip.gba.sav", "", 0);
    CHECK(!opened(&m, "Chip.gba"));
    gba_close(&m);
    static uint8_t file[131072];
    file[5] = 77;
    stage_bytes("/gba/Chip.gba.sav", file, 32768);
    CHECK(!opened(&m, "Chip.gba"));
    CHECK_EQ(gba_read(m.gba, 0x0e000005, 1), 255);
    CHECK(gba_save(&m));
    gba_close(&m);
    save = stage_file_bytes("/gba/Chip.gba.sav", &n);
    CHECK(save && n == 32768 && save[5] == 77);
    stage_bytes("/gba/Chip.gba.sav", file, sizeof file);
    CHECK(opened(&m, "Chip.gba"));
    gba_close(&m);
    stage_close();
}
static void library(void)
{
    stage_language("pl");
    stage_card_in(false);
    os_app_t test = app_gba;
    test.open = capture_open;
    stage_open(&test);
    CHECK(stage_picture("no-card"));
    start();
    CHECK(stage_picture("sun-run"));
    start();
    CHECK(stage_picture("flight"));
    press(OS_KEY_ESC);
    CHECK(stage_picture("pause"));
    press(OS_KEY_UP);
    start();
    stage_card_in(true);
    /* An ARM counter in battery RAM. Default SRAM is erased to FF. */
    uint8_t cart[512] = {0};
    wr32(cart, 0xea00002e);
    wr32(cart + 192, 0xe3a0040e);
    wr32(cart + 196, 0xe5d01000);
    wr32(cart + 200, 0xe2811001);
    wr32(cart + 204, 0xe5c01000);
    wr32(cart + 208, 0xeafffffe);
    stage_bytes("/gba/Counter.GBA", cart, sizeof cart);
    stage_bytes("/gba/Flight.gba", sun_rom, sizeof sun_rom);
    stage_file("/gba/ignored.gb", "");
    stage_file("/gba/.hidden.gba", "");
    press(OS_KEY_TAB);
    press(OS_KEY_DOWN);
    CHECK(stage_picture("list"));
    start();
    leave();
    size_t n;
    const uint8_t *save = stage_file_bytes("/gba/Counter.GBA.sav", &n);
    CHECK(save && n == 32768 && save[0] == 0 && save[1] == 255);
    /* Esc on the library hands control back to the system. */
    os_key_t esc = {.code = OS_KEY_ESC, .kind = OS_PRESS};
    CHECK(!app_gba.key(session, &esc, stage_now()));
    start();
    stage_close();
    save = stage_file_bytes("/gba/Counter.GBA.sav", &n);
    CHECK(save && save[0] == 1);
    stage_bytes("/games/set/Counter.GBA", cart, sizeof cart);
    for (unsigned i = 0; i < 2; i++) {
        stage_opened("/games/set/Counter.GBA");
        stage_open(&app_gba);
        stage_wait(500);
        stage_close();
        save = stage_file_bytes("/games/set/Counter.GBA.sav", &n);
        CHECK(save && n == 32768 && save[0] == i);
    }
    save = stage_file_bytes("/gba/Counter.GBA.sav", &n);
    CHECK(save && save[0] == 1);
    stage_language("ru");
    stage_file("/gba/Counter.GBA.sav", "bad");
    stage_open(&app_gba);
    start();
    CHECK(stage_picture("bad-save"));
    stage_close();
    CHECK(!strcmp(stage_file_text("/gba/Counter.GBA.sav"), "bad"));
    /* A truncated save path could name the cartridge itself. */
    char path[OS_PATH_MAX + 1];
    memset(path, 'a', sizeof path);
    path[0] = path[200] = path[400] = '/';
    strcpy(path + OS_PATH_MAX - 4, ".gba");
    stage_bytes(path, cart, sizeof cart);
    stage_opened(path);
    stage_open(&app_gba);
    stage_wait(500);
    CHECK(stage_picture("bad-save"));
    press(OS_KEY_ESC);
    CHECK(!stage_is_open());
    const uint8_t *intact = stage_file_bytes(path, &n);
    CHECK(intact && n == sizeof cart && !memcmp(intact, cart, n));
    stage_language("en");
    stage_open(&app_gba);
    machine_t m;
    CHECK(!opened(&m, "Flight.gba"));
    CHECK(!gba_play(&m, NULL, 0));
    for (unsigned i = 0; i < m.gba->slots + 2; i++)
        gba_write(m.gba, 0x02000004 + i * 1024, i + 1, 4);
    CHECK(m.scratch && m.gba->swapped);
    CHECK_EQ(gba_read(m.gba, 0x02000004, 4), 1);
    /* A save must survive leaving SRAM on the card and reading it
     * back into a full cache with no spare app-sized buffers. */
    for (unsigned i = 0; i < 32; i++)
        gba_write(m.gba, 0x0e000003 + i * 1024, i + 1, 1);
    for (unsigned i = 0; i < m.gba->slots; i++) {
        if (!(i % 16))
            m.gba->reads = m.gba->writes = 0;
        gba_write(m.gba, 0x02000008 + i * 1024, i + 1, 4);
    }
    CHECK(!m.gba->resident[256]);
    CHECK(gba_save(&m));
    save = stage_file_bytes("/gba/Flight.gba.sav", &n);
    CHECK(save && n == 32768);
    if (save && n == 32768)
        for (unsigned i = 0; i < 32; i++)
            CHECK_EQ(save[i * 1024 + 3], i + 1);

    gba_close(&m);
    stage_card_in(true);
    CHECK(!opened(&m, "Flight.gba"));
    stage_card_in(false);
    CHECK_EQ(gba_read(m.gba, 0x08001400, 4), 0);
    CHECK_EQ(m.gba->error, GBA_IO);
    stage_card_in(true);
    gba_close(&m);
    stage_close();
}
/* The list with nothing but the built-in game, in the languages of the other pictures. */
static void no_games(const char *language)
{
    stage_card_in(false);
    stage_language(language);
    stage_open(&app_gba);
    CHECK(pictured("no-card", language));
    stage_close();
    stage_card_in(true);
    stage_language("en");
}
/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_READING, OS_FONT_14, 216, 0},
        {TEXT_UNSUPPORTED, OS_FONT_17_BOLD, 216, 0},
        {TEXT_STOPPED, OS_FONT_17_BOLD, 216, 0},
    };
    console_fits();
    WORDS_FIT(places);
}
/* A mixer of our own, for the loops that run in C. Each of them does what one of the
 * games' does and has the same clocks, in another order. loops.h has them by their
 * hash. Once they run in C and once in the interpreter, for the same random time from
 * event to event: nothing may tell the two apart. */
unsigned gba_ran;
bool gba_off;
enum {
    PLAIN,
    VOICE_LR,
    VOICE_R9,
    ECHO,
    ADD_1,
    ADD_4,
    UPPER_1,
    UPPER_4,
    CLIP,
    CLIP_128,
    FOLD,
    MIXERS
};
enum { MIX_CODE = 0x2000, MIX_ROM = 1 << 20 };
static const uint32_t plain[] = {
    0xe5957630, 0xe5956000,                         /* ldr r7, [r5, #0x630]; ldr r6, [r5] */
    0xe0d300d1,                                     /* ldrsb r0, [r3], #1 */
    0xe001009a, 0xe3c118ff, 0xe0816466,             /* mul, bic, add r6, r1, r6, ror #8 */
    0xe001009b, 0xe3c118ff, 0xe0817467,             /* the same for r7 */
    0xe2955101, 0x3afffff6,                         /* adds r5, r5, #1 << 30; bcc */
    0xe5857630, 0xe4856004, 0xe2588004, 0xcafffff0, /* str, str, subs r8, r8, #4; bgt */
};
static const uint32_t voice_lr[] = {
    0xe5957630, 0xe5956000,                         /* ldr r7, [r5, #0x630]; ldr r6, [r5] */
    0xe009019e, 0xe08ee004, 0xe0809bc9,             /* mul r9, lr, r1; add lr, lr, r4; add */
    0xe00c099a, 0xe3ccc8ff, 0xe08c6466,             /* mul, bic, add r6, r12, r6, ror #8 */
    0xe00c099b, 0xe3ccc8ff, 0xe08c7467,             /* the same for r7 */
    0xe1b09bae, 0x0a000007, 0xe3cee5fe,             /* lsrs r9, lr, #23; beq; bic */
    0xe0522009, 0xda00000a, 0xe2599001, 0x00800001, /* subs r2; ble; subs r9; addeq r0 */
    0x11b300d9, 0xe1f310d1, 0xe0411000,             /* ldrsbne r0; ldrsb r1; sub r1 */
    0xe2955101, 0x3affffea,                         /* adds r5, r5, #1 << 30; bcc */
    0xe5857630, 0xe4856004, 0xe2588004, 0xcaffffe4, /* str, str, subs r8, r8, #4; bgt */
};
static const uint32_t voice_r9[] = {
    0xe5957630, 0xe5956000,                         /* as above with lr and r9 exchanged */
    0xe00e0199, 0xe0899004, 0xe080ebce, 0xe00c0e9a, 0xe3ccc8ff, 0xe08c6466, 0xe00c0e9b,
    0xe3ccc8ff, 0xe08c7467, 0xe1b0eba9, 0x0a000007, 0xe3c995fe, 0xe052200e, 0xda00000a,
    0xe25ee001, 0x00800001, 0x11b300de, 0xe1f310d1, 0xe0411000, 0xe2955101, 0x3affffea,
    0xe5857630, 0xe4856004, 0xe2588004, 0xcaffffe4,
};
static const uint32_t echo[] = {
    0xe1d500d0, 0xe19510d6, 0xe0800001,             /* ldrsb r0, [r5]; ldrsb r1, [r5, r6]; add */
    0xe19710d6, 0xe0800001, 0xe0d710d1, 0xe0800001, /* and of r7 */
    0xe0010390, 0xe1a004c1, 0xe3100080, 0x12800001, /* mul r1, r0, r3; asr #9; tst; addne */
    0xe7c50006, 0xe4c50001, 0xe2544001, 0xcafffff0, /* strb, strb, subs r4, r4, #1; bgt */
};
/* The others repeat these. The last two words are the comparison and the jump. */
static const uint32_t add[] = {
    0xe080c424, 0xe0844005, 0xe1dc80d0, /* add r12, r0, r4, lsr #8; add r4, r4, r5; ldrsb r8 */
    0xe1d1c0f0, 0xe02cc896, 0xe0c1c0b2, /* ldrsh r12, [r1]; mla r12, r6, r8, r12; strh */
    0xe1d2c0f0, 0xe02cc897, 0xe0c2c0b2, 0xe1510003, 0x3a000000,
};
static const uint32_t upper[] = {
    0xe080c424, 0xe0844005, 0xe1dc80d0, 0xe0090698, 0xe1d1c0f0, /* ...; mul r9, r8, r6; ldrsh */
    0xe08cc449, 0xe0c1c0b2, 0xe0090798, 0xe1d2c0f0,             /* add r12, r12, r9, asr #8 */
    0xe08cc449, 0xe0c2c0b2, 0xe1510003, 0x3a000000,
};
static const uint32_t cut[] = {
    0xe0d030f2, 0xe013c005, 0x113c0005, /* ldrsh r3, [r0], #2; ands r12, r3, r5; teqne */
    0x10843fa3, 0xe4c13001,             /* addne r3, r4, r3, lsr #31; strb r3, [r1], #1 */
    0xe1500002, 0x1a000000,
};
static const uint32_t cut_128[] = {
    0xe0d030f2, 0xe3330000, 0x4283307f, 0xe1a033c3, /* ...; teq r3, #0; addmi; asr #7 */
    0xe013c005, 0x113c0005, 0x10843fa3, 0xe4c13001, 0xe1500002, 0x1a000000,
};
static const uint32_t half[] = {
    0xe1d1c0f0, 0xe1d050f0, 0xe085500c, 0xe0c050b2, /* ldrsh r12; ldrsh r5; add; strh r5 */
    0xe08cc004, 0xe1a0c35c, 0xe0c1c0b2,             /* add r12; asr r12, r12, r3; strh r12 */
    0xe1500002, 0x3a000000,
};
static const struct {
    const uint32_t *code;
    uint8_t words, times, changed; /* a word that may be another, see mix */
} mixers[] = {
    [PLAIN] = {plain, 15, 0, 6},      [VOICE_LR] = {voice_lr, 27, 0, 8},
    [VOICE_R9] = {voice_r9, 27, 0, 8}, [ECHO] = {echo, 15, 0, 2},
    [ADD_1] = {add, 11, 1, 5},        [ADD_4] = {add, 11, 4, 5},
    [UPPER_1] = {upper, 13, 1, 6},    [UPPER_4] = {upper, 13, 4, 6},
    [CLIP] = {cut, 7, 8, 2},          [CLIP_128] = {cut_128, 10, 8, 3},
    [FOLD] = {half, 9, 8, 2},
};
static bool read_noise(void *user, unsigned off, void *data, unsigned bytes)
{
    (void)user;
    CHECK(off + bytes <= MIX_ROM);
    for (unsigned i = 0; i < bytes; i++, off++)
        ((uint8_t *)data)[i] = off == 0xb2 ? 0x96 : off * 0x9e3779b1u >> 21;
    return true;
}
static unsigned install(unsigned what, uint32_t *at)
{
    const uint32_t *code = mixers[what].code;
    unsigned words = mixers[what].words, n = 0;
    if (!mixers[what].times)
        memcpy(at, code, (n = words) * 4);
    else {
        for (unsigned i = 0; i < mixers[what].times; i++, n += words - 2)
            memcpy(at + n, code, (words - 2) * 4);
        at[n++] = code[words - 2];
        at[n] = code[words - 1] | ((0u - n - 2) & 0xffffff);
        n++;
    }
    at[n] = 0xe28dd004; /* add sp, sp, #4; b */
    at[n + 1] = 0xeafffffd;
    return n;
}
static uint32_t noted(uint32_t h, const void *data, size_t bytes)
{
    for (uint32_t w; bytes >= 4; bytes -= 4, data = (const uint8_t *)data + 4) {
        memcpy(&w, data, 4);
        h = (h ^ w) * 0x01000193;
    }
    return h;
}
static uint32_t luck;
static uint32_t below(uint32_t n)
{
    luck ^= luck << 13;
    luck ^= luck >> 17;
    luck ^= luck << 5;
    return (luck >> 4) % n;
}
/* Where a voice lies: mostly in the cartridge, else in IWRAM or EWRAM. */
static uint32_t voice_at(void)
{
    unsigned n = below(8);
    if (n > 1)
        return 0x08000200 + below(MIX_ROM / 2);
    return n ? 0x03004000 + below(8192) : 0x02000000 + below(65536);
}
static void voice_of(unsigned what)
{
    uint32_t *r = g->cpu.r;
    uint32_t one = 0x03000000 + 0x4000 + below(1024) * 4, two = one + 0x630;
    unsigned loud = below(4) ? 128 : 1; /* silence changes nothing in memory */
    for (unsigned i = 0; i < 15; i++)
        r[i] = below(1 << 20);
    r[13] = 0;
    switch (what) {
    case PLAIN:
    case VOICE_LR:
    case VOICE_R9:
        r[0] = below(200) - 100;
        r[1] = below(200) - 100;
        r[2] = 1 + below(1500);
        r[3] = voice_at();
        r[4] = below(4) ? below(1 << 23) : below(5 << 23);
        r[5] = one;
        r[8] = 1 + below(400);
        r[10] = below(loud) << 16;
        r[11] = below(loud) << 16;
        r[9] = below(1 << 23);
        r[14] = below(1 << 23);
        break;
    case ECHO:
        r[3] = below(loud * 2);
        r[4] = 1 + below(500);
        r[5] = one + below(4);
        r[6] = below(2) ? 0x630 : 0x700 + below(64);
        r[7] = one + below(1024);
        if (!r[3] && below(2)) { /* over the loop itself, which becomes nothing */
            r[5] = 0x03000000 + MIX_CODE - below(300);
            r[4] = 0x03000000 + MIX_CODE + 64 - r[5];
        }
        break;
    case ADD_1:
    case ADD_4:
    case UPPER_1:
    case UPPER_4:
        r[0] = voice_at();
        r[1] = one;
        r[2] = below(8) ? two : one + 2;
        r[3] = one + 2 * (1 + below(400));
        r[4] = below(4096);
        r[5] = below(4) ? below(512) : below(70000);
        r[6] = below(loud) * (what >= UPPER_1 ? 256 : 1);
        r[7] = below(loud);
        break;
    case CLIP:
    case CLIP_128:
        r[0] = one;
        r[1] = one + 0x1000 + below(4);
        r[2] = one + 16 * (1 + below(40));
        r[4] = 127;
        r[5] = 0xff80;
        break;
    case FOLD:
        r[0] = one;
        r[1] = two;
        r[2] = one + 2 * (1 + below(700));
        r[3] = 1 + below(8);
        r[4] = 1u << (r[3] - 1);
        break;
    }
}
enum { MIX_TIMES = 3000 };
static unsigned mix(unsigned what, bool native, uint32_t *log)
{
    size_t bytes = sizeof(gba_t) + 40 * GBA_PAGE + 4;
    CHECK_EQ(gba_init(g, bytes, NULL, MIX_ROM, read_noise, spill), GBA_OK);
    luck = 77 + what;
    uint32_t *code = (uint32_t *)(void *)(g->iwram + MIX_CODE);
    unsigned end = 0, over = 0;
    gba_ran = 0;
    gba_off = !native;
    g->cpu.pc = ~0u;
    for (unsigned i = 0; i < MIX_TIMES; i++) {
        g->strange[0] = g->strange[1] = NULL;
        if (g->cpu.pc >= 0x03000000 + MIX_CODE + end * 4 || g->error || ++over > 60) {
            over = 0;
            g->error = GBA_OK;
            for (unsigned j = 0; j < 4096; j++)
                wr16(g->iwram + 0x4000 + 2 * j, below(65536) >> below(9));
            end = install(what, code);
            voice_of(what);
            g->cpu.psr = 31;
            g->cpu.pc = 0x03000000 + MIX_CODE;
            g->cpu.pipe_pc = 0;
            g->cpu.data_bus = false;
        } else if (!below(12)) /* The game rewrites its loop: another volume or a shift. */
            code[mixers[what].changed] ^= what <= VOICE_R9 ? 1 : 1u << 12;
        g->limit = g->cycles + 1 + below(below(4) ? 700 : 3000);
        gba_execute(g);
        uint32_t h = noted(g->cycles, g->cpu.r, sizeof g->cpu.r);
        h = noted(h ^ g->cpu.psr ^ g->reads << 8 ^ g->clock << 16, &g->loop, sizeof g->loop);
        h = noted(h ^ g->cpu.pc, g->iwram, sizeof g->iwram);
        h = noted(h, g->stamp, sizeof g->stamp);
        g->reads = g->writes = 0;
        log[i] = h;
    }
    gba_off = false;
    return gba_ran;
}
static void mixing(void)
{
    static uint32_t in_c[MIX_TIMES], as_it_is[MIX_TIMES];
    for (unsigned what = 0; what < MIXERS; what++) {
        unsigned ran = mix(what, true, in_c);
        CHECK(ran > 2000);
        CHECK_EQ(mix(what, false, as_it_is), 0);
        unsigned same = 0;
        while (same < MIX_TIMES && in_c[same] == as_it_is[same])
            same++;
        CHECK_EQ(same, MIX_TIMES);
    }
}
/* The extra test-only table entries in loops.h describe these artificial
 * inputs. Call the mixer directly, with room for one complete iteration.
 * Check packed samples, signed deltas, pointer changes and cycle debits. */
static void packed_samples(void)
{
    static const unsigned clocks[] = {75, 83, 30};
    static const unsigned advance[] = {4, 8, 1};
    static const unsigned gains[][4] = {{2, 4, 6, 8}, {1, 2, 4, 6}, {2}};
    for (unsigned kind = 0; kind < 3; kind++) {
        CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, spill), GBA_OK);
        unsigned count = kind == 2 ? 19 : 40;
        unsigned op = 0xca000000u | ((0u - count - 1) & 0xffffff);
        uint32_t *code = (uint32_t *)(void *)(g->iwram + MIX_CODE);
        memset(code, 0, count * 4);
        code[0] = kind + 1;
        code[count - 1] = op;
        const uint8_t *ip = (const uint8_t *)code;
        uint32_t *r = g->cpu.r;
        r[2] = kind == 2 ? 9 : 0xff000000;
        r[3] = 0x03003000;
        r[4] = kind == 2 ? 1u << 23 : 0;
        r[5] = 0x03004000 + (kind == 2 ? 20 : 0);
        r[6] = r[12] = 1;
        r[7] = 0;
        r[8] = 5;
        r[11] = 0x20003;
        for (unsigned i = 0; i <= 8; i++)
            g->iwram[0x3000 + i] = 1 + i + (kind == 0);
        uint32_t *out = (uint32_t *)(void *)(g->iwram + 0x4000);
        for (unsigned i = 0; i < 4; i++)
            out[i] = 13 + i;
        g->loop.left = 2;
        g->loop.watch = true;
        CHECK_EQ(gba_mix(g, op, ip, 400).left, 400);
        g->loop.watch = false;
        CHECK_EQ(gba_mix(g, op, ip, 28).left, 28);
        mixed_t m = gba_mix(g, op, ip, 400);
        CHECK(m.ip == ip);
        CHECK_EQ(m.left, 400 - clocks[kind]);
        CHECK_EQ(g->loop.left, 1);
        CHECK_EQ(r[3], 0x03003000 + advance[kind]);
        CHECK_EQ(r[5], kind == 2 ? 0x03004014 : 0x03004010);
        CHECK_EQ(r[8], kind == 2 ? 4 : 1);
        for (unsigned i = 0; i < 4; i++)
            CHECK_EQ(out[i], 13 + i + gains[kind][i] * r[11]);
    }
}

/* Compare a whole slice against stopping after every instruction. The
 * destination crosses a page. An overlapping source must see earlier stores. */
static void byte_loops(void)
{
    static const uint32_t arm[] = {
        0xe7565004, /* ldrb r5, [r6, -r4] */
        0xe4c65001, /* strb r5, [r6], #1 */
        0xe2577001, /* subs r7, r7, #1 */
        0x1afffffb, /* bne */
    };
    static const uint16_t thumb[] = {
        0x7825, /* ldrb r5, [r4] */
        0x7035, /* strb r5, [r6] */
        0x3401, 0x3601, 0x3f01, /* increment both pointers and decrement r7 */
        0x428f, 0xd1f8, /* cmp r7, r1 and bne */
    };
    /* The pointer trails the destination by one byte. Both shapes
     * have forward overlap. The second can leave after a single byte. */
    static const uint32_t two[] = {
        0xe7565004, 0xe5e65001, 0xe7565004, 0xe5e65001, 0xe2577001, 0x1afffff9,
    };
    static const uint32_t each[] = {
        0xe7565004, 0xe5e65001, 0xe2577001, 0x0a000003,
        0xe7565004, 0xe5e65001, 0xe2577001, 0x1afffff7,
    };
    /* Spilled pointers at [r6] and [r6+4], count at [r6+8]. */
    static const uint16_t spilled[] = {
        0x68b0, 0x1e41, 0x1c08, 0x60b0, 0x2101, 0x42c8, 0xd100, 0xe009, 0x1d30,
        0x6801, 0x6832, 0x7813, 0x700b, 0x3201, 0x6032, 0x3101, 0x6001, 0xe7ed,
    };
    static const uint16_t wait[] = {0x881a, 0x2a03, 0xd9fc}; /* LDRH, CMP #3, BLS */
    /* Read r5 from r3 and store it at alternate halfwords through r6.
     * Bias the entries whose low byte matches the key after shifting. */
    static const uint32_t stride[] = {
        0xe0d350b2, 0xe1510c05, 0x1a000002, 0xe0855004, 0xe3540000,
        0x12844001, 0xe0c650b4, 0xe2577001, 0x1afffff6,
    };
    for (unsigned trial = 0; trial < 56; trial++)
        for (unsigned limit = 40; limit < 1233; limit += 17) {
            unsigned kind = trial % 12;
            bool uniform = trial >= 24 && trial < 48;
            if (uniform)
                kind = trial % 3 == 2 ? 7 : trial % 3;
            uint32_t expect = 0;
            for (unsigned single = 0; single < 2; single++) {
                CHECK_EQ(gba_init(g, sizeof ram, NULL, sizeof sun_rom, read_rom, spill), GBA_OK);
                unsigned to = kind == 6 ? 0x030011cc : 0x020001cc;
                unsigned distance = 7;
                if (uniform) {
                    /* One, two and four byte periods, then a misaligned
                     * back reference that has to materialize the page. */
                    static const uint32_t fill[] = {0, 0x9d579d57, 0x12345678, 0x12345678};
                    unsigned variant = trial / 3 % 4;
                    distance = variant == 3 ? 1 : 1u << variant;
                    gba_uniform(g, 0, fill[variant]);
                } else
                    for (unsigned i = 0; i < 7; i++)
                        gba_store(g, to - 7 + i, 69 + i, 1);
                gba_chip(g, GBA_FLASH128);
                g->bank = 1;
                g->identify = kind == 4;
                if (kind == 2 || kind == 4) {
                    uint8_t *page = gba_page(g, SAVE_BASE + 128, true);
                    CHECK(page);
                    for (unsigned i = 0; i < GBA_PAGE; ++i)
                        page[i] = i * 19;
                }
                g->cpu.pc = 0x03000000;
                g->cpu.r[6] = to;
                g->cpu.r[7] = 128;
                if (trial >= 48) {
                    unsigned from = to + (trial & 1 ? 8 : 512);
                    g->cpu.r[1] = trial & 2 ? 0x02000000 : 0;
                    g->cpu.r[3] = from;
                    g->cpu.r[4] = trial & 4 ? 0 : ~1u;
                    for (unsigned j = 0; j < 128; j++)
                        gba_store(g, from + j * 2, 0x9000 + (j & 3), 2);
                    memcpy(g->iwram, stride, sizeof stride);
                } else if (kind >= 8) {
                    g->cpu.psr |= THUMB;
                    g->cpu.r[3] = 0x04000100;
                    memcpy(g->iwram, wait, sizeof wait);
                    gba_io(g, 0x102, 128 | (kind - 8), 0xffff);
                    /* A second timer can overflow during the wait. */
                    gba_io(g, 0x104, 0xffc0, 0xffff);
                    gba_io(g, 0x106, 192, 0xffff);
                } else if (kind == 7) {
                    g->cpu.psr |= THUMB;
                    g->cpu.r[6] = 0x03001000;
                    wr32(g->iwram + 4096, to - distance);
                    wr32(g->iwram + 4100, to);
                    wr32(g->iwram + 4104, 17);
                    memcpy(g->iwram, spilled, sizeof spilled);
                } else if (kind == 5 || kind == 6) {
                    g->cpu.r[4] = 6;
                    g->cpu.r[6]--;
                    g->cpu.r[7] = 59;
                    if (kind == 5)
                        memcpy(g->iwram, two, sizeof two);
                    else
                        memcpy(g->iwram, each, sizeof each);
                } else if (kind) {
                    g->cpu.psr |= THUMB;
                    g->cpu.r[4] = kind == 1 ? to - distance : 0x0e000000;
                    memcpy(g->iwram, thumb, sizeof thumb);
                } else {
                    g->cpu.r[4] = distance;
                    memcpy(g->iwram, arm, sizeof arm);
                }
                /* Start observing at the first back edge as well as running
                 * uninterrupted. A moving pointer must never put the CPU to sleep. */
                g->loop.left = trial % 24 < 12 ? 250 : 1;
                g->stop = limit;
                while (g->cycles < limit && !g->error) {
                    g->limit = single ? g->cycles + 1 : limit;
                    gba_execute(g);
                }
                CHECK_EQ(g->error, GBA_OK);
                /* Each call unpacks PSR into scratch flags. Only the packed
                 * bits are architectural. A pipeline is live at pipe_pc. */
                uint32_t h = noted(g->cycles, g->cpu.r, sizeof g->cpu.r);
                h = noted(h, &g->cpu.psr, sizeof g->cpu.psr);
                h = noted(h, &g->cpu.pc, sizeof g->cpu.pc);
                h = noted(h, &g->cpu.pipe_pc, sizeof g->cpu.pipe_pc);
                if (g->cpu.pipe_pc)
                    h = noted(h, g->cpu.pipe, sizeof g->cpu.pipe);
                h ^= g->cpu.data_bus;
                h = noted(h, &g->loop, sizeof g->loop);
                h = noted(h, g->iwram, sizeof g->iwram);
                h = noted(h, g->io, sizeof g->io);
                h = noted(h, &g->timed, sizeof g->timed);
                h = noted(h, g->ticks, sizeof g->ticks);
                h = noted(h, g->resident, sizeof g->resident);
                h = noted(h, g->fill, sizeof g->fill);
                h = noted(h, g->pool, g->used * GBA_PAGE);
                if (single)
                    CHECK_EQ(h, expect);
                else
                    expect = h;
            }
        }
}

int main(void)
{
#if GBA_JIT
    rejected_site();
    blocks(g, sizeof ram, 2048);
    block_memory(g, sizeof ram);
#endif
    demo();
    paging();
    packed_pages();
    streamed_pages();
    burst_pages();
    flash();
    eeprom(6);
    eeprom(14);
    prefetch();
    bios();
    copies();
    byte_loops();
    register_jump();
    pipeline();
    pairs();
    arm_pairs();
    irq_io();
    poll_keys();
    mode_switch();
    check_dispatch();
    irq_stack_test();
    raster();
    video_store();
    multiply();
    events();
    scenes();
    fades();
    solid_tiles();
    wrapped_tiles();
    scaled_bitmap();
    timer_change();
    pacing();
    library();
    chips();
    for (int i = 0; i < LANGUAGES; i++)
        no_games(languages[i]);
    words();
    mixing();
    packed_samples();
    TEST_END();
}
