#include "internal.h"

/* The page of the cartridge at an offset. A partial final bank mirrors down by each remaining
 * address line. */
static unsigned page_at(const snes_t *s, unsigned offset)
{
    if (offset >= s->rom_size) {
        unsigned base = 0, size = s->rom_size;
        for (unsigned bit = SNES_MAX >> 1; offset >= size; bit >>= 1) {
            if (!(offset & bit))
                continue;
            offset -= bit;
            if (size > bit) {
                size -= bit;
                base += bit;
            }
        }
        offset += base;
    }
    return offset & ~(SNES_PAGE - 1);
}
/* The core holds two pages, one with code and one with data. Only the last two asked for stay
 * valid, so the one that is kept is asked for once more. */
enum { NO_PAGE = 1u << 31 };
static const uint8_t *page(snes_t *s, unsigned at, unsigned keep)
{
    if (s->error)
        return NULL;
    if (keep != NO_PAGE)
        s->page(s->user, keep);
    const uint8_t *p = s->page(s->user, at);
    if (!p) {
        s->error = SNES_IO;
        s->until = 0;
    }
    return p;
}
static uint8_t rom(snes_t *s, unsigned address)
{
    if (address - s->data_at >= SNES_PAGE) {
        unsigned at = page_at(s, s->hirom ? address & 0x3fffff
                                          : (address & 0x7f0000) >> 1 | (address & 0x7fff));
        const uint8_t *p = at == s->code_page ? s->code : page(s, at, s->code_page);
        s->data_at = NO_PAGE;
        if (!p)
            return 0;
        s->data = p;
        s->data_page = at;
        s->data_at = address & ~(SNES_PAGE - 1);
    }
    return s->data[address - s->data_at];
}

static bool cart_ram(snes_t *s, unsigned bank, unsigned a, unsigned *index)
{
    if (!s->save_size)
        return false;
    if (s->hirom) {
        if ((bank & 0x60) != 0x20 || a < 0x6000 || a >= 0x8000)
            return false;
        *index = ((bank << 13) | (a & 8191)) & (s->save_size - 1);
    } else {
        if ((bank & 0x70) != 0x70 || a >= 0x8000)
            return false;
        *index = ((bank << 15) | a) & (s->save_size - 1);
    }
    return true;
}

static uint8_t b_read(snes_t *s, unsigned r)
{
    if (r < 64) {
        s->still = false;
        return snes_ppu_read(s, r);
    }
    if (r < 128)
        return s->ports[r & 3];
    if (r == 128) {
        s->still = false;
        return s->ram[s->waddr++ & 0x1ffff];
    }
    return s->open_bus;
}
static void b_write(snes_t *s, unsigned r, uint8_t v)
{
    if (r < 64)
        snes_ppu_write(s, r, v);
    /* Acknowledge IPL transfers only. There is no SPC700 or DSP here. */
    else if (r < 128)
        s->ports[r & 3] = v;
    else if (r == 128)
        s->ram[s->waddr++ & 0x1ffff] = v;
    else if (r <= 131) {
        unsigned shift = (r - 129) * 8;
        s->waddr = (s->waddr & ~(255u << shift)) | ((unsigned)v << shift);
    }
}
static uint8_t io_read(snes_t *s, unsigned a)
{
    if (a < 0x2200)
        return b_read(s, a & 255);
    if (a >= 0x4300 && a < 0x4380)
        return s->dma[(a >> 4) & 7][a & 15];
    switch (a) {
    case 0x4016: {
        unsigned v = s->strobe ? s->buttons : s->serial;
        s->still = false;
        if (!s->strobe)
            s->serial = (v << 1) | 1;
        return v >> 15;
    }
    case 0x4017:
        return 0x1c;
    case 0x4210: {
        bool n = s->nmi;
        s->still &= !n;
        s->nmi = false;
        return n ? 0x82 : 2;
    }
    case 0x4211: {
        bool f = s->irq;
        s->still &= !f;
        s->irq = false;
        return f ? 128 : 0;
    }
    case 0x4212:
        s->beam = true;
        return (s->line > 224 ? 128 : 0) | (s->cycles >= SNES_HBLANK ? 64 : 0) |
               ((s->io[0] & 1) && s->line >= 225 && s->line < 228);
    case 0x4213:
        return s->io[1];
    case 0x4214:
        return s->quotient;
    case 0x4215:
        return s->quotient >> 8;
    case 0x4216:
        return s->product;
    case 0x4217:
        return s->product >> 8;
    case 0x4218:
        return s->joy;
    case 0x4219:
        return s->joy >> 8;
    default:
        return a >= 0x421a && a <= 0x421f ? 0 : s->open_bus;
    }
}

/* The CPU's window for its code: work RAM or a page of the cartridge. Elsewhere it has none. */
void snes_code(snes_t *s, unsigned address)
{
    unsigned bank = address >> 16, a = address & 65535, index;
    s->code_page = NO_PAGE;
    s->code_size = 0;
    if ((bank & 0xfe) == 0x7e) {
        s->code = s->ram + (address & 0x10000);
        s->code_at = address & 0xff0000;
        s->code_size = 65536;
    } else if (!(bank & 0x40) && a < 8192) {
        s->code = s->ram;
        s->code_at = address & 0xff0000;
        s->code_size = 8192;
    } else if (((bank & 0x40) || a >= 32768) && !cart_ram(s, bank, a, &index)) {
        rom(s, address);
        if (s->data_at == NO_PAGE)
            return;
        s->code = s->data;
        s->code_at = s->data_at;
        s->code_page = s->data_page;
        s->code_size = SNES_PAGE;
    }
}

uint8_t snes_read(snes_t *s, unsigned address)
{
    address &= 0xffffff;
    unsigned bank = address >> 16, a = address & 65535, index;
    if ((bank & 0xfe) == 0x7e)
        return s->ram[address & 0x1ffff];
    if (!(bank & 0x40) && a < 0x8000) {
        if (a < 8192)
            return s->ram[a];
        if ((a >= 0x2100 && a < 0x2200) || (a >= 0x4000 && a < 0x4380))
            return io_read(s, a);
        if (a < 0x6000 || !s->hirom)
            return s->open_bus;
    }
    if (cart_ram(s, bank, a, &index))
        return s->sram[index];
    if (!(bank & 0x40) && a < 0x8000)
        return s->open_bus;
    return rom(s, address);
}

static const uint8_t pattern[8][4] = {{0},          {0, 1},       {0, 0}, {0, 0, 1, 1},
                                      {0, 1, 2, 3}, {0, 1, 0, 1}, {0, 0}, {0, 0, 1, 1}};
static const uint8_t length[8] = {1, 2, 2, 4, 4, 4, 2, 4};

/* Work RAM and pages of the cartridge as bytes that follow one another, or NULL. */
static const uint8_t *bytes_at(snes_t *s, unsigned a, unsigned *room)
{
    unsigned index;
    if (!(a & 0x40e000) || (a & 0xfe0000) == 0x7e0000) {
        unsigned size = a & 0x400000 ? 0x10000 : 0x2000;
        *room = size - (a & (size - 1));
        return s->ram + (a & (a & 0x400000 ? 0x1ffff : 0x1fff));
    }
    if ((!(a & 0x400000) && (a & 65535) < 0x8000) || cart_ram(s, a >> 16, a & 65535, &index))
        return NULL;
    rom(s, a);
    if (s->data_at == NO_PAGE)
        return NULL;
    *room = SNES_PAGE - (a - s->data_at);
    return s->data + (a - s->data_at);
}
/* Words for the two VRAM ports, with the address going up after the second one. */
static void to_vram(snes_t *s, const uint8_t *from, unsigned words, unsigned by)
{
    static const uint8_t steps[] = {1, 32, 128, 128};
    snes_ppu_t *p = &s->ppu;
    unsigned va = p->va, step = steps[p->regs[0x15] & 3];
    for (unsigned i = 0; i < words; i++, from += 2 * by, va += step)
        *(snes_half_t *)(s->vram + (va * 2 & 65535)) = from[0] | from[by] << 8;
    p->va = va;
    from -= 2 * by;
    p->regs[0x18] = from[0];
    p->regs[0x19] = from[by];
}
static void transfer(snes_t *s, uint8_t *d, unsigned bank, unsigned address, unsigned n, int inc)
{
    unsigned mode = d[0] & 7, i = 0;
    bool reverse = d[0] & 128;
    s->cycles += n + 1;
    s->still = false;
    while (!reverse && inc >= 0 && i < n && !s->error) {
        unsigned room, run = n - i;
        const uint8_t *from = bytes_at(s, bank << 16 | (address & 65535), &room);
        if (!from)
            break;
        if (inc && run > room)
            run = room;
        if (mode == 1 && d[1] == 0x18 && !(i & 1) && run > 1 && (s->ppu.regs[0x15] & 0x8c) == 0x80) {
            run &= ~1u;
            to_vram(s, from, run / 2, inc);
        } else
            for (unsigned k = 0; k < run; k++)
                b_write(s, (d[1] + pattern[mode][(i + k) & (length[mode] - 1)]) & 255,
                        from[inc ? k : 0]);
        i += run;
        address += inc ? run : 0;
    }
    for (; i < n && !s->error; i++, address += inc) {
        unsigned b = (d[1] + pattern[mode][i % length[mode]]) & 255;
        unsigned a = (bank << 16) | (address & 65535);
        /* DMA cannot access the CPU's DMA control registers on bus A. */
        if (!(bank & 0x40) && ((a & 0xff00) == 0x2100 || (a & 0xfe00) == 0x4200))
            continue;
        if (reverse)
            snes_write(s, a, b_read(s, b));
        else
            b_write(s, b, snes_read(s, a));
    }
}
static void dma(snes_t *s, unsigned mask)
{
    for (int i = 0; i < 8; i++) {
        if (!(mask & (1 << i)))
            continue;
        uint8_t *d = s->dma[i];
        unsigned addr = word(d + 2), n = word(d + 5);
        if (!n)
            n = 65536;
        int inc = d[0] & 8 ? 0 : d[0] & 16 ? -1 : 1;
        transfer(s, d, d[4], addr, n, inc);
        put_word(d + 2, addr + n * inc);
        put_word(d + 5, 0);
    }
}

/* Fetch each HDMA table entry at its first line. Bit 7 means transfer on
 * every line in the group. Indirect mode keeps its data pointer in DAS. */
static void hdma(snes_t *s, bool init)
{
    if (init)
        s->hdma = s->io[12];
    s->still = false;
    for (int i = 0; i < 8; i++) {
        if (!(s->hdma & (1 << i)))
            continue;
        uint8_t *d = s->dma[i];
        if (init) {
            put_word(d + 8, word(d + 2));
            d[10] = 0;
            continue;
        }
        bool first = !d[10];
        unsigned addr = word(d + 8), bank = d[4] << 16;
        if (first) {
            d[10] = snes_read(s, bank | addr);
            addr = (addr + 1) & 65535;
            if (!d[10]) {
                s->hdma &= ~(1 << i);
                continue;
            }
            if (d[0] & 64) {
                d[5] = snes_read(s, bank | addr);
                d[6] = snes_read(s, bank | ((addr + 1) & 65535));
                addr = (addr + 2) & 65535;
            }
        }
        if (first || (d[10] & 128)) {
            unsigned n = length[d[0] & 7];
            if (d[0] & 64) {
                unsigned data = word(d + 5);
                transfer(s, d, d[7], data, n, 1);
                put_word(d + 5, data + n);
            } else {
                transfer(s, d, d[4], addr, n, 1);
                addr += n;
            }
        }
        put_word(d + 8, addr);
        if (--d[10] == 128)
            d[10] = 0;
    }
}
void snes_write(snes_t *s, unsigned address, uint8_t v)
{
    unsigned bank = (address >> 16) & 255, a = address & 65535, index;
    s->open_bus = v;
    s->still = false;
    if ((bank & 0xfe) == 0x7e) {
        s->ram[address & 0x1ffff] = v;
        return;
    }
    if (cart_ram(s, bank, a, &index)) {
        if (s->sram[index] != v) {
            s->sram[index] = v;
            s->dirty = true;
        }
        return;
    }
    if (bank & 0x40)
        return;
    if (a < 8192)
        s->ram[a] = v;
    else if ((a & 0xff00) == 0x2100)
        b_write(s, a & 255, v);
    else if (a == 0x4016) {
        if ((v & 1) || s->strobe)
            s->serial = s->buttons;
        s->strobe = v & 1;
    } else if (a >= 0x4300 && a < 0x4380)
        s->dma[(a >> 4) & 7][a & 15] = v;
    else if (a >= 0x4200 && a <= 0x420d) {
        uint8_t old = s->io[a & 15];
        s->io[a & 15] = v;
        switch (a & 15) {
        case 0:
            if (!(v & 48))
                s->irq = false;
            if ((v & 128) && !(old & 128) && s->nmi) {
                s->pending = true;
                s->until = 0;
            }
            break;
        case 3:
            s->product = s->io[2] * v;
            break;
        case 6: {
            unsigned n = word(s->io + 4);
            s->quotient = v ? n / v : 65535;
            s->product = v ? n % v : n;
            break;
        }
        case 11:
            dma(s, v);
            break;
        case 12:
            s->hdma &= v;
            break;
        case 13:
            s->fast = v & 1;
            break;
        }
    }
}

static int header(snes_t *s, unsigned base, uint8_t out[64])
{
    if (base + 64 > s->rom_size)
        return -1;
    for (unsigned i = 0; i < 64; i++)
        out[i] = rom(s, (base & 0x8000) << 1 | 0x8000 | ((base + i) & 0x7fff));
    unsigned mode = out[21] & 0xef;
    if (out[61] < 128 || (out[61] == 255 && out[60] == 255))
        return -1;
    int score = (mode == (base == 0x7fc0 ? 0x20 : 0x21)) ? 5 : 0;
    if ((word(out + 28) ^ word(out + 30)) == 65535)
        score += 3;
    if (out[23] >= 5 && out[23] <= 12)
        score++;
    return score;
}

snes_result_t snes_init(snes_t *s, uint8_t *memory, size_t bytes, unsigned size, snes_page_t page,
                        void *user)
{
    memset(s, 0, sizeof *s);
    if (!memory || bytes < SNES_RAM)
        return s->error = SNES_NO_RAM;
    if (!page || !size || size > SNES_MAX || (size & 32767))
        return s->error = SNES_BAD_ROM;
    s->user = user;
    s->page = page;
    s->rom_size = size;
    s->code_page = s->data_at = NO_PAGE;
    uint8_t low[64], high[64];
    int lo = header(s, 0x7fc0, low), hi = header(s, 0xffc0, high);
    if (s->error)
        return s->error;
    if (hi < 0 && lo < 0)
        return s->error = SNES_BAD_ROM;
    s->hirom = hi > lo;
    s->data_at = NO_PAGE; /* The headers were read as in a LoROM. */
    uint8_t *h = s->hirom ? high : low;
    if ((h[21] & 0xef) != (s->hirom ? 0x21 : 0x20) || h[22] > 2)
        return s->error = SNES_CHIP;
    s->pal = h[25] >= 2 && h[25] <= 12;
    if (h[22] && h[24]) {
        if (h[24] > 5)
            return s->error = SNES_NO_RAM;
        s->save_size = 1024u << h[24];
        if (bytes < SNES_RAM + s->save_size)
            return s->error = SNES_NO_RAM;
        s->battery = h[22] == 2;
    }
    s->ram = memory;
    s->vram = memory + SNES_WRAM;
    s->sram = memory + SNES_RAM;
    memset(memory, 0, SNES_RAM + s->save_size);
    s->cpu = (snes_cpu_t){.pc = word(h + 60), .s = 0x1ff, .p = I | M | X, .emu = true};
    s->ppu.regs[0] = 0x80;
    s->ports[0] = 0xaa;
    s->ports[1] = 0xbb;
    s->io[1] = 255;
    return SNES_OK;
}

/* The cycle of the IRQ on this line, or end without one. V-IRQ alone holds from the line's start. */
static unsigned irq_at(const snes_t *s, unsigned end)
{
    unsigned mode = s->io[0] & 48;
    if (!mode || ((mode & 32) && s->line != (word(s->io + 9) & 511)))
        return end;
    return mode & 16 ? (word(s->io + 7) & 511) * end / 341 : 0;
}

snes_result_t snes_frame(snes_t *s, uint16_t buttons, snes_line_t output, void *user)
{
    s->buttons = buttons & 0xfff0;
    s->still = false;
    unsigned lines = s->pal ? 312 : 262;
    s->nmi = false;
    s->ppu.regs[62] = 0;
    hdma(s, true);
    for (s->line = 0; s->line < lines && !s->error; s->line++) {
        unsigned end = s->fast ? 200 : 170;
        if (s->line == 225) {
            s->nmi = true;
            s->still = false;
            if (s->io[0] & 1)
                s->joy = s->buttons;
            if (s->io[0] & 128)
                s->pending = true;
        }
        for (unsigned at = irq_at(s, end); at < end;) {
            snes_execute(s, at);
            /* The program may have stopped or moved the IRQ by now. A dot behind the beam is lost. */
            unsigned now = irq_at(s, end);
            if (now == at || (!now && !(s->io[0] & 16))) {
                s->irq = true;
                s->still = false;
                s->cpu.wait = false;
            }
            if (now <= at)
                break;
            at = now;
        }
        snes_execute(s, end);
        if (s->error)
            break;
        s->cycles -= end;
        s->loop.cycles -= end;
        if (s->beam)
            s->still = false;
        if (s->line < 224) {
            if (output)
                snes_render(s, s->line, output, user);
            if (s->hdma)
                hdma(s, false);
        }
    }
    return s->error;
}
