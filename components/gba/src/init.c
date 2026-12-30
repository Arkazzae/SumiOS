/* Setup only runs once. Keep it in flash so the resident interpreter
 * and the cartridge cache have room to share internal SRAM. */
#include "internal.h"

gba_result_t gba_init(gba_t *g, size_t bytes, void *user, unsigned size, gba_rom_t rom,
                      gba_swap_t swap)
{
    /* The links and the code keep up to 33 pages, so one more can always go. The word
     * after the last page is for the processor, which reads ahead of the end of its page. */
    enum { AFTER = 4 };
    if (!g || bytes < sizeof(*g) + (2 * GBA_LINKS + 2) * GBA_PAGE + AFTER)
        return GBA_MEMORY;
    memset(g, 0, sizeof *g);
    if (size < 192 || size > GBA_MAX || !rom)
        return GBA_BAD;
#if GBA_JIT
    bytes = gba_jit_init(g, bytes);
#endif
    g->slots = (bytes - sizeof *g - AFTER) / GBA_PAGE;
    if (g->slots > 112 && swap) {
        g->slots -= GBA_PACK_BYTES / GBA_PAGE;
        g->pack = (uint8_t *)(g + 1) + g->slots * GBA_PAGE + AFTER;
        wr16(g->pack + GBA_PACK_PENDING + 2, 0);
    }
    if (g->slots > GBA_SLOTS)
        g->slots = GBA_SLOTS;
    g->pool = (uint8_t *)(g + 1);
    g->rom = rom;
    g->swap = swap;
    g->user = user;
    g->size = size;
    for (unsigned i = SAVE_BASE; i < GBA_WRITABLE; i++)
        g->fill[i] = ~0u;
    g->cpu.pc = 0x08000000;
    g->cpu.psr = 31;
    g->cpu.zero = 1;
    g->cpu.r[13] = 0x03007f00;
    g->cpu.bank[2][0] = 0x03007fa0;
    g->cpu.bank[3][0] = 0x03007fe0;
    g->latch = 0xe129f000;
    g->loop.left = g->loop.wait = GBA_WAIT;
    gba_unlink(g);
    gba_io(g, 0x204, 0, 65535);
    REG(0) = 128;
    REG(0x20) = REG(0x26) = REG(0x30) = REG(0x36) = 256;
    REG(0x130) = 1023;
    REG(0x300) = 1;
    REG(0x88) = 0x200;
    const uint8_t *header = cartridge(g, 0x08000000);
    if (!header)
        return g->error;
    if (header[0xb2] != 0x96 && (header[3] & 0xfe) != 0xea)
        return GBA_BAD;
    return GBA_OK;
}
