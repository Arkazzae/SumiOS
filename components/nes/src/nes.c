#include "nes_internal.h"

static const uint8_t *page(nes_t *n, unsigned slot, unsigned offset)
{
    if (!n->page)
        return n->program + offset;
    if (!n->page_error) {
        const uint8_t *p = n->page(n->user, slot, offset);
        if (p)
            return p;
        n->page_error = n->jam = true;
    }
    /* A failed mapping can happen in the middle of an instruction. */
    return n->chr_ram;
}

static void map_prg(nes_t *n, unsigned slot, unsigned bank)
{
    n->prg[slot] = page(n, slot, bank % (n->programs * 2) * NES_PAGE);
}

static void map_chr(nes_t *n, unsigned slot, unsigned bank)
{
    if (n->pages) {
        bank %= n->pages * 4;
        n->chr[slot] = page(n, 4 + slot, n->programs * 16384 + bank * NES_PATTERN);
    } else
        n->chr[slot] = n->chr_ram + (bank & 7) * NES_PATTERN;
}

static void map(nes_t *n, unsigned lo, unsigned hi, unsigned a, unsigned b)
{
    for (unsigned i = 0; i < 4; i++) {
        map_prg(n, i, 2 * (i < 2 ? lo : hi) + (i & 1));
        map_chr(n, i, 4 * a + i);
        map_chr(n, 4 + i, 4 * b + i);
    }
}

/* MMC3 register pairs. The two 2 KiB CHR banks always begin on even pages. */
static void mmc3_bank(nes_t *n, unsigned r)
{
    unsigned v = n->mmc3.reg[r];
    unsigned flip = n->mmc3.select & 128 ? 4 : 0;
    if (r < 2) {
        map_chr(n, flip + r * 2, v & 254);
        map_chr(n, flip + r * 2 + 1, v | 1);
    } else if (r < 6)
        map_chr(n, (r + 2) ^ flip, v);
    else if (r == 6) {
        unsigned swap = n->mmc3.select & 64 ? 2 : 0;
        map_prg(n, swap, v & 63);
        map_prg(n, 2 - swap, n->programs * 2 - 2);
    } else
        map_prg(n, 1, v & 63);
}

static void mmc3(nes_t *n, unsigned addr, uint8_t data)
{
    unsigned r = n->mmc3.select & 7;
    switch (addr & 0xe001) {
    case 0x8000: {
        unsigned changed = n->mmc3.select ^ data;
        n->mmc3.select = data;
        if (changed & 64)
            mmc3_bank(n, 6);
        if (changed & 128)
            for (unsigned i = 0; i < 6; i++)
                mmc3_bank(n, i);
        break;
    }
    case 0x8001:
        if (n->mmc3.reg[r] != data) {
            n->mmc3.reg[r] = data;
            mmc3_bank(n, r);
        }
        break;
    case 0xa000:
        if (n->mirror != MIRROR_FOUR)
            n->mirror = data & 1 ? MIRROR_HORIZONTAL : MIRROR_VERTICAL;
        break;
    case 0xa001:
        n->protect = !(data & 128);
        n->read_only = (data & 64) != 0;
        break;
    case 0xc000: n->mmc3.latch = data; break;
    case 0xc001: n->mmc3.count = 0; break; /* reload on the next A12 edge */
    case 0xe000: n->mmc3.enabled = n->mmc3.pending = false; break;
    case 0xe001: n->mmc3.enabled = true; break;
    }
}

/* Count only rises separated by a low fetch group. The background fetches
 * all use one table. With tall sprites the table is selected per tile and
 * the empty slots fetch tile $ff. See nesdev.org/wiki/MMC3#IRQ_Specifics. */
static void mmc3_fetch(nes_t *n, int y)
{
    unsigned bg = (n->ctrl >> 4) & 1;
    unsigned high = n->ctrl & 8 ? 255 : 0;
    if (n->ctrl & 32) {
        high = 255;
        unsigned slot = 0;
        /* A sprite fetched on line y is drawn on the line below. */
        int end = y < NES_HEIGHT - 1 && !nes_covered(n, y + 1) ? 0 : 256;
        for (int i = 0; i < end && slot < 8; i += 4) {
            if ((unsigned)(y - n->sprites[i]) >= 16 || y == 261)
                continue;
            if (!(n->sprites[i + 1] & 1))
                high &= ~(1u << slot);
            slot++;
        }
    }
    high |= bg << 8;
    unsigned edges = high & ~((high << 1) | bg);
    while (edges) {
        int dot = 260 + 8 * __builtin_ctz(edges);
        nes_cpu(n, dot);
        if (!(n->mask & 24))
            break;
        if (n->mmc3.count)
            n->mmc3.count--;
        else
            n->mmc3.count = n->mmc3.latch;
        if (!n->mmc3.count && n->mmc3.enabled)
            n->mmc3.pending = true;
        edges &= edges - 1;
    }
}

static void mmc1(nes_t *n)
{
    unsigned bank = n->bank & 15, mode = n->control & 12;
    unsigned a = n->chr0, b = n->chr1;
    if (!(n->control & 16)) {
        a &= ~1u;
        b = a + 1;
    }
    n->protect = (n->bank & 16) != 0;
    n->mirror = n->control & 3;
    if (mode == 12)
        map(n, bank, n->programs - 1, a, b);
    else if (mode == 8)
        map(n, 0, bank, a, b);
    else
        map(n, bank & ~1u, bank | 1, a, b);
}

void nes_banks(nes_t *n, unsigned addr, uint8_t data)
{
    switch (n->mapper) {
    case 1:
        if (data & 0x80) {
            n->serial = 16;
            n->control |= 12;
        } else {
            bool complete = n->serial & 1;
            n->serial = (uint8_t)((n->serial >> 1) | ((data & 1) << 4));
            if (!complete)
                return;
            switch ((addr >> 13) & 3) {
            case 0: n->control = n->serial; break;
            case 1: n->chr0 = n->serial; break;
            case 2: n->chr1 = n->serial; break;
            case 3: n->bank = n->serial; break;
            }
            n->serial = 16;
        }
        mmc1(n);
        break;
    case 2:
        map(n, data, n->programs - 1, 0, 1);
        break;
    case 3:
        map(n, 0, 1, data * 2, data * 2 + 1);
        break;
    case 4:
        mmc3(n, addr, data);
        break;
    case 7:
        n->mirror = data & 16 ? MIRROR_HIGH : MIRROR_LOW;
        map(n, (data & 7) * 2, (data & 7) * 2 + 1, 0, 1);
        break;
    case 66:
        map(n, (data >> 4 & 3) * 2, (data >> 4 & 3) * 2 + 1, (data & 3) * 2, (data & 3) * 2 + 1);
        break;
    }
}

/* NES 2.0 sizes may be encoded as 2^E * (2*M + 1) bytes. Our boards
 * require whole PRG/CHR units. Bound the shift before forming a size. */
static unsigned units(unsigned low, unsigned high, unsigned shift)
{
    if (high != 15)
        return low | high << 8;
    unsigned exponent = low >> 2;
    if (exponent < shift || exponent > 19)
        return 4096;
    return (2 * (low & 3) + 1) << (exponent - shift);
}

nes_result_t nes_init(nes_t *n, const uint8_t *image, size_t size)
{
    return nes_init_paged(n, image, size, NULL, NULL);
}

nes_result_t nes_init_paged(nes_t *n, const uint8_t *image, size_t size, nes_page_t fetch,
                            void *user)
{
    if (size < 16 || memcmp(image, "NES\032", 4))
        return NES_BAD_FILE;
    unsigned mapper = (image[6] >> 4) | (image[7] & 0xf0);
    unsigned prg = image[4], chr = image[5], trainer = image[6] & 4 ? 512 : 0;
    bool nes2 = (image[7] & 12) == 8;
    if (nes2) {
        /* Standard boards, NTSC or dual-region. Also accept game-only
         * PlayChoice dumps without the arcade firmware or extra ROMs. */
        if ((image[7] & 1) || image[8] || (image[12] != 0 && image[12] != 2) ||
            image[14] || (image[10] && image[10] != 7 && image[10] != 0x70) ||
            (image[11] && image[11] != 7))
            return NES_UNSUPPORTED;
        prg = units(prg, image[9] & 15, 14);
        chr = units(chr, image[9] >> 4, 13);
        if ((!chr && !image[11]) || prg > 32 || chr > 32)
            return NES_UNSUPPORTED;
    } else if ((image[7] & 15) || (image[9] & 1) || image[8] > 1)
        return NES_UNSUPPORTED;
    if (!prg || size != 16 + trainer + prg * 16384 + chr * 8192)
        return NES_BAD_FILE;
    switch (mapper) {
    case 0:
        if (prg > 2 || chr > 1)
            return NES_UNSUPPORTED;
        break;
    case 1:
        if (prg > 16 || chr > 16 || (image[6] & 8))
            return NES_UNSUPPORTED;
        break;
    case 2:
        if (chr > 1)
            return NES_UNSUPPORTED;
        break;
    case 3:
        if (prg > 2)
            return NES_UNSUPPORTED;
        break;
    case 4:
        if (prg < 2 || prg > 32 || chr > 32)
            return NES_UNSUPPORTED;
        break;
    case 7:
        if (prg > 16 || (prg & 1) || chr || (image[6] & 8))
            return NES_UNSUPPORTED;
        break;
    case 66:
        if ((prg & 1) || prg > 8 || chr > 4)
            return NES_UNSUPPORTED;
        break;
    default:
        return NES_UNSUPPORTED;
    }
    memset(n, 0, sizeof *n);
    n->programs = prg;
    n->program = fetch ? NULL : image + 16 + trainer;
    n->page = fetch;
    n->user = user;
    n->pages = chr * 2;
    n->mapper = (uint8_t)mapper;
    n->mirror = image[6] & 8 ? MIRROR_FOUR : image[6] & 1 ? MIRROR_VERTICAL : MIRROR_HORIZONTAL;
    n->battery = nes2 ? image[10] == 0x70 : (image[6] & 2) != 0;
    if (trainer)
        memcpy(n->sram + 4096, image + 16, trainer);
    if (mapper == 4) {
        static const uint8_t start[] = {0, 2, 4, 5, 6, 7, 0, 1};
        memcpy(n->mmc3.reg, start, sizeof start);
        map_prg(n, 3, prg * 2 - 1);
        for (unsigned i = 0; i < 8; i++)
            mmc3_bank(n, i);
    } else if (!mapper)
        map(n, 0, 1, 0, 1);
    else
        nes_banks(n, 0x8000, mapper == 1 ? 0x80 : 0);
    if (n->page_error)
        return NES_NO_PAGE;
    n->sp = 0xfd;
    n->flags = 0x24;
    n->pc = (uint16_t)(n->prg[3][0x1ffc] | (n->prg[3][0x1ffd] << 8));
    n->noise = 1;
    n->dot = 21;
    n->cycles = 7;
    return NES_OK;
}

size_t nes_frame(nes_t *n, uint8_t buttons, nes_scanline_t line, void *user, int16_t *pcm)
{
    size_t count = 0;
    n->buttons = buttons;
    n->idle = 0;
    for (int y = 0; y < 262; y++) {
        n->hit = 0;
        if (y < NES_HEIGHT)
            nes_picture(n, y, line, user);
        if (y == 241) {
            n->status |= 0x80;
            if (n->ctrl & 0x80)
                n->nmi = true;
        }
        if (y == 261)
            n->status = 0;
        int dots = y == 261 && n->odd && (n->mask & 24) ? 340 : 341;
        if (y < NES_HEIGHT || y == 261) {
            nes_cpu(n, 257);
            if (n->mask & 24) {
                if (y < NES_HEIGHT)
                    nes_scroll(n);
                else
                    n->v = n->t;
                if (n->mapper == 4)
                    mmc3_fetch(n, y);
            }
        }
        nes_cpu(n, dots);
        if (n->jam)
            return 0;
        if (n->hit)
            n->status |= 0x40;
        n->dot -= dots;
        nes_sound_tick(n, (unsigned)dots, pcm, &count);
    }
    n->odd = !n->odd;
    return count;
}
