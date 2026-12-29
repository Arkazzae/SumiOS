/* HuCard bus, joypad, IRQ controller and clocks. */
#include "internal.h"
void pce_turn(uint8_t *page)
{
    for (unsigned i = 0; i < 8192; i++) {
        unsigned v = page[i];
        v = ((v & 0x55) << 1) | ((v >> 1) & 0x55);
        v = ((v & 0x33) << 2) | ((v >> 2) & 0x33);
        page[i] = (v << 4) | (v >> 4);
    }
}
void pce_map(pce_t *p, unsigned w, uint8_t b)
{
    uint8_t *ram = b >= 248 && b < 252 ? p->ram : NULL;
    uint8_t *save = p->cart_ram && b >= 64 && b < 68 ? p->save + (b - 64) * 8192 : NULL;
    p->cpu.mpr[w] = b;
    p->in[w] = ram ? ram - w * 8192 : save ? save - w * 8192 : NULL;
    p->out[w] = ram ? ram - w * 8192 : NULL;
}
/* Puts the cartridge page of a window in place. A window whose page may go with this request
 * loses it, and asks again when it is needed. */
bool pce_ask(pce_t *p, unsigned w)
{
    unsigned b = p->cpu.mpr[w];
    if (b >= 128 || p->error)
        return false;
    unsigned page = p->large && b >= 64 ? (b + 64 * p->bank) % p->pages : p->map[b];
    p->cpu.loop = NULL;
    p->asked++;
    for (unsigned i = 0; i < 8; i++)
        if (p->cpu.mpr[i] < 128 && p->asked - p->stamp[i] >= 8 &&
            !(p->cart_ram && p->cpu.mpr[i] >= 64 && p->cpu.mpr[i] < 68))
            p->in[i] = NULL;
    const uint8_t *data = p->page(p->user, page | (p->reversed ? PCE_TURNED : 0));
    if (!data) {
        p->error = true;
        return false;
    }
    p->stamp[w] = p->asked;
    p->in[w] = data - w * 8192;
    return true;
}
uint8_t pce_read(pce_t *p, uint16_t a)
{
    unsigned w = a >> 13, b = p->cpu.mpr[w];
    if (p->in[w] || pce_ask(p, w))
        return p->in[w][a];
    a &= 8191;
    if (b != 255)
        return 255;
    if (a < 0x800) {
        if (p->cpu.speed == 3)
            p->wait++;
        return pce_video_read(p, a);
    }
    switch (a >> 10) {
    case 2:
        break;
    case 3:
        p->io = (p->io & 128) | p->timer;
        break;
    case 4: {
        unsigned pad = p->pad_port ? 0 : p->pad;
        p->io = (p->usa ? 0xb0 : 0xf0) |
                ((p->lines & 2) || p->pad_port >= 5 ? 0 : ~(p->lines & 1 ? pad : pad >> 4) & 15);
        break;
    }
    case 5:
        if (a & 2)
            p->io = (p->io & 248) | (a & 1 ? pending(p) : p->mask);
        break;
    default:
        return 255;
    }
    return p->io;
}
int pce_glance(pce_t *p, unsigned a)
{
    if (p->cpu.mpr[a >> 13] != 255)
        return -1;
    unsigned port = a & 8191;
    if (port >= 0x800)
        return pce_read(p, a);
    /* These reads change something, so a loop around them is not idle. */
    if (port >= 1024 ? (port & 7) == 5 : (port & 3) == 3 ? p->index == 2 : !(port & 3) && p->status & 63)
        p->cpu.loop = NULL;
    return pce_video_read(p, port) | (p->cpu.speed == 3) << 8;
}
int pce_place(pce_t *p, unsigned a, uint8_t v)
{
    if (p->cpu.mpr[a >> 13] != 255)
        return -1;
    a &= 8191;
    if (a < 0x800) {
        if (a < 1024 && (a & 2) && p->index == 18)
            return -1; /* May start a transfer. */
        pce_video_write(p, a, v);
        return (p->cpu.speed == 3) << 8;
    }
    if (a >= 0xc00)
        return -1;
    p->io = v;
    pce_audio_write(p, a & 15, v);
    return 0;
}
void pce_write(pce_t *p, uint16_t a, uint8_t v)
{
    unsigned b = p->cpu.mpr[a >> 13];
    if (p->out[a >> 13]) {
        p->out[a >> 13][a] = v;
        return;
    }
    a &= 8191;
    if (b != 255) {
        if (p->large && !b && (a & ~3) == 0x1ff0 && p->bank != (a & 3)) {
            p->bank = a & 3;
            for (unsigned i = 0; i < 8; i++)
                if (p->cpu.mpr[i] >= 64 && p->cpu.mpr[i] < 128)
                    pce_map(p, i, p->cpu.mpr[i]);
        }
        if (p->cart_ram && b >= 64 && b < 68) {
            uint8_t *d = &p->save[(b - 64) * 8192 + a];
            if (*d != v) {
                p->dirty = true;
                *d = v;
            }
        }
        return;
    }
    if (a < 0x800) {
        if (p->cpu.speed == 3)
            p->wait++;
        pce_video_write(p, a, v);
        return;
    }
    if (a >= 0x1800)
        return;
    p->io = v;
    switch (a >> 10) {
    case 2:
        pce_audio_write(p, a & 15, v);
        break;
    case 3:
        if (!(a & 1))
            p->reload = v & 127;
        else {
            if ((v & 1) && !p->enabled) {
                p->timer = p->reload;
                p->elapsed = 0;
            }
            p->enabled = v & 1;
        }
        break;
    case 4:
        if (v & ~p->lines & 2)
            p->pad_port = 0;
        else if ((v & 3) == 1 && !(p->lines & 1) && p->pad_port < 5)
            p->pad_port++;
        p->lines = v;
        break;
    case 5:
        if ((a & 3) == 2)
            p->mask = v & 7;
        else if ((a & 3) == 3)
            p->fired = false;
        break;
    }
}
bool pce_init(pce_t *p, void *user, pce_page_t page, unsigned bytes, bool usa)
{
    memset(p, 0, sizeof(*p));
    if (bytes < 8192 || bytes > 0x280000 || (bytes & 8191))
        return false;
    p->user = user;
    p->page = page;
    p->pages = bytes >> 13;
    p->large = bytes > 0x100000;
    unsigned blocks[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    if (bytes == 0x60000) {
        blocks[2] = 0;
        blocks[3] = 1;
        for (int i = 4; i < 8; i++)
            blocks[i] = 2;
    } else if (bytes == 0x30000) {
        for (unsigned i = 0; i < 8; i++)
            blocks[i] = (i & 3) == 3 ? 2 : i & 3;
    } else {
        unsigned n = bytes >> 17;
        if (!n)
            n = 1;
        while (n < 8) {
            unsigned chunk = n & -n;
            for (unsigned i = 0; i < chunk; i++)
                blocks[n + i] = blocks[n + i - chunk];
            n += chunk;
        }
    }
    for (unsigned i = 0; i < 128; i++)
        p->map[i] = (blocks[i >> 4] * 16 + (i & 15)) % p->pages;
    p->cpu.speed = 12;
    p->cpu.s = 255;
    p->cpu.p = 4;
    p->cpu.masked = true;
    pce_map(p, 0, 255);
    pce_map(p, 1, 248);
    p->reg[10] = 0x202;
    p->reg[11] = 0x41f;
    p->reg[12] = 0xf02;
    p->reg[13] = 239;
    p->reg[14] = 4;
    p->reversed = pce_read(p, 0xffff) < 224;
    if (p->reversed)
        pce_map(p, 7, 0); /* Ask for the page again. */
    p->usa = usa || p->reversed;
    p->cpu.pc = pce_read(p, 0xfffe);
    p->cpu.pc |= pce_read(p, 0xffff) << 8;
    p->cart_ram = true;
    for (unsigned i = 0; i < 8; i++)
        if (pce_read(p, 0xff26 + i) != (uint8_t)"POPULOUS"[i])
            p->cart_ram = false;
    return !p->error && p->cpu.pc >= 0xe000;
}
void pce_frame(pce_t *p, unsigned pad, pce_line_t line, int16_t *pcm)
{
    unsigned lines = p->vce & 4 ? 263 : 262;
    unsigned top = (p->reg[12] >> 8) + (p->reg[12] & 31);
    unsigned h = (p->reg[13] & 511) + 1;
    if (top >= lines - 1)
        top = 0;
    if (h >= lines - top)
        h = lines - 1 - top;
    p->samples = 0;
    p->pad = pad;
    p->cpu.loop = NULL;
    for (unsigned y = 0; y < lines && !p->error; y++) {
        unsigned div = p->vce & 2 ? 2 : p->vce & 1 ? 3 : 4;
        if (y == top) {
            p->scroll = p->reg[8];
            p->blank = false;
        }
        if (y >= top && y < top + h)
            pce_video_line(p, y - top, h, line);
        if (y == top + h) {
            pce_run(p, 9 * div);
            pce_blank(p, div);
        }
        unsigned compare = 1365 + ((p->reg[11] & 127) + 1) * 8 * div -
                           (div == 4   ? 1288
                            : div == 3 ? 1305
                                       : 1324);
        pce_run(p, compare < 1365 ? compare : 1364);
        if (((y + 65 - top) & 1023) == (p->reg[6] & 1023) && (p->reg[5] & 4))
            p->status |= 4;
        pce_run(p, 1365);
        p->cycles -= 1365;
        p->scroll++;
        pce_audio_line(p, pcm);
    }
}
