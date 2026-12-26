#include "nes_internal.h"

static void map(nes_t *n, unsigned lo, unsigned hi, unsigned a, unsigned b)
{
    n->prg[0] = n->program + (lo % n->programs) * 16384;
    n->prg[1] = n->program + (hi % n->programs) * 16384;
    n->chr[0] = n->patterns + (a % n->pages) * 4096;
    n->chr[1] = n->patterns + (b % n->pages) * 4096;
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
    case 7:
        n->mirror = data & 16 ? MIRROR_HIGH : MIRROR_LOW;
        map(n, (data & 7) * 2, (data & 7) * 2 + 1, 0, 1);
        break;
    case 66:
        map(n, (data >> 4 & 3) * 2, (data >> 4 & 3) * 2 + 1, (data & 3) * 2, (data & 3) * 2 + 1);
        break;
    }
}

nes_result_t nes_init(nes_t *n, const uint8_t *image, size_t size)
{
    if (size < 16 || memcmp(image, "NES\032", 4) || !image[4])
        return NES_BAD_FILE;
    if ((image[7] & 15) || (image[9] & 1) || image[8] > 1)
        return NES_UNSUPPORTED;
    unsigned mapper = (image[6] >> 4) | (image[7] & 0xf0);
    unsigned prg = image[4], chr = image[5], trainer = image[6] & 4 ? 512 : 0;
    if (size != 16 + trainer + prg * 16384 + chr * 8192)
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
    n->program = image + 16 + trainer;
    n->patterns = chr ? n->program + prg * 16384 : n->chr_ram;
    n->pages = chr ? chr * 2 : 2;
    n->mapper = (uint8_t)mapper;
    n->mirror = image[6] & 8 ? MIRROR_FOUR : image[6] & 1 ? MIRROR_VERTICAL : MIRROR_HORIZONTAL;
    n->battery = (image[6] & 2) != 0;
    if (trainer)
        memcpy(n->sram + 4096, image + 16, trainer);
    map(n, 0, 1, 0, 1);
    nes_banks(n, 0x8000, mapper == 1 ? 0x80 : 0);
    n->sp = 0xfd;
    n->flags = 0x24;
    n->pc = (uint16_t)(n->prg[1][0x3ffc] | (n->prg[1][0x3ffd] << 8));
    n->noise = 1;
    n->dot = 21;
    n->cycles = 7;
    return NES_OK;
}

size_t nes_frame(nes_t *n, uint8_t buttons, nes_scanline_t line, void *user, int16_t *pcm)
{
    size_t count = 0;
    n->buttons = buttons;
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
