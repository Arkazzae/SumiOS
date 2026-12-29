/* What a cartridge saves in: 32 KiB SRAM, Flash of 64 or 128 KiB, or a
 * serial EEPROM of up to 8 KiB. All of them live in the pages from SAVE_BASE on. */
#include "internal.h"

static unsigned load(gba_t *g, unsigned at)
{
    unsigned tag = SAVE_BASE + (at >> PAGE_BITS);
    const uint8_t *p = gba_page(g, tag, false);
    return (p ? p[at & INSIDE] : g->fill[tag] >> ((at & 3) * 8)) & 255;
}
static void store(gba_t *g, unsigned at, unsigned v)
{
    uint8_t *p = gba_page(g, SAVE_BASE + (at >> PAGE_BITS), true);
    if (p && p[at & INSIDE] != v) {
        p[at & INSIDE] = v;
        g->dirty = true;
    }
}
void gba_chip(gba_t *g, gba_chip_t chip)
{
    g->chip = chip;
}
unsigned gba_chip_bytes(const gba_t *g)
{
    static const uint8_t kib[] = {32, 64, 128, 8};
    return kib[g->chip] * 1024;
}

/* Every flash command starts with AA at 5555 and 55 at 2AAA. */
enum { IDLE, UNLOCK, COMMAND, ERASE, ERASE_UNLOCK, ERASE_COMMAND, PROGRAM, BANK };
static void erase(gba_t *g, unsigned page, unsigned count)
{
    while (count--)
        gba_uniform(g, SAVE_BASE + page++, ~0u);
    g->dirty = true;
}
static void flash(gba_t *g, unsigned a, unsigned v)
{
    unsigned state = g->command, bank = g->bank * 65536;
    g->command = IDLE;
    switch (state) {
    case IDLE:
    case ERASE:
        if (a == 0x5555 && v == 0xaa)
            g->command = state + 1;
        else if (v == 0xf0)
            g->identify = false;
        break;
    case UNLOCK:
    case ERASE_UNLOCK:
        if (a == 0x2aaa && v == 0x55)
            g->command = state + 1;
        break;
    case COMMAND:
        if (a != 0x5555)
            break;
        if (v == 0x90 || v == 0xf0)
            g->identify = v == 0x90;
        g->command = v == 0x80 ? ERASE : v == 0xa0 ? PROGRAM : v == 0xb0 ? BANK : IDLE;
        break;
    case ERASE_COMMAND:
        if (v == 0x10 && a == 0x5555)
            erase(g, 0, gba_chip_bytes(g) / GBA_PAGE);
        else if (v == 0x30)
            erase(g, (bank + (a & 0xf000)) / GBA_PAGE, 4096 / GBA_PAGE);
        break;
    case PROGRAM: /* Programming only clears bits. */
        store(g, bank + a, load(g, bank + a) & v);
        break;
    case BANK:
        if (!a && g->chip == GBA_FLASH128)
            g->bank = v & 1;
        break;
    }
}
unsigned gba_chip_read(gba_t *g, unsigned a)
{
    if (g->chip == GBA_EEPROM)
        return 255;
    if (g->chip == GBA_SRAM)
        return load(g, a & 32767);
    a &= 65535;
    if (g->identify && a < 2) /* Sanyo LE26FV10N1TS, SST 39VF512 */
        return g->chip == GBA_FLASH128 ? (a ? 0x13 : 0x62) : (a ? 0xd4 : 0xbf);
    return load(g, g->bank * 65536 + a);
}
void gba_chip_write(gba_t *g, unsigned a, unsigned v)
{
    if (g->chip == GBA_SRAM)
        store(g, a & 32767, v);
    else if (g->chip != GBA_EEPROM)
        flash(g, a & 65535, v);
}

/* One bit a transfer: a start bit, 1 to read, the address, 64 bits to write, a
 * stop bit. The length of the DMA tells a chip of 512 bytes from one of 8 KiB. */
void gba_serial_start(gba_t *g, unsigned count)
{
    if (count == 9 || count == 73)
        g->width = 6;
    else if (count == 17 || count == 81)
        g->width = 14;
    g->bits = 0;
}
void gba_serial_write(gba_t *g, unsigned bit)
{
    unsigned head = 2 + (g->width ? g->width : 14);
    g->left = 0;
    if (!g->bits)
        g->shift = 0;
    if (!g->bits && !(bit & 1))
        return;
    if (++g->bits <= head) {
        g->shift = g->shift << 1 | (bit & 1);
        if (g->bits == head) {
            g->block = g->shift & ((1u << (head - 2)) - 1) & 1023;
            g->reading = g->shift >> (head - 2) & 1;
        }
        return;
    }
    if (g->reading) {
        for (unsigned i = 0; i < 8; i++)
            g->shift = g->shift << 8 | load(g, g->block * 8 + i);
        g->left = 68;
        g->bits = 0;
    } else if (g->bits <= head + 64)
        g->shift = g->shift << 1 | (bit & 1);
    else {
        for (unsigned i = 0; i < 8; i++)
            store(g, g->block * 8 + i, (g->shift >> (56 - 8 * i)) & 255);
        g->bits = 0;
    }
}
/* Four bits of nothing come before the data. Afterwards 1 says that it is ready. */
unsigned gba_serial_read(gba_t *g)
{
    if (!g->left)
        return 1;
    return --g->left < 64 ? (g->shift >> g->left) & 1 : 0;
}
