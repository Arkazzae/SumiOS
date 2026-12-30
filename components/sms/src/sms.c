/* Cartridge, controller ports and SN76489. Timing follows SolOS emu/sms. */
#include "internal.h"

/* The pages in use count as asked for just now, so the host keeps them. */
static const uint8_t *page(sms_t *s, unsigned number)
{
    for (unsigned i = 0; i < SMS_PAGES; i++)
        if (s->held[i] && s->number[i] == number)
            return s->held[i];
    unsigned slot;
    for (;;) {
        slot = s->oldest;
        s->oldest = (slot + 1) % SMS_PAGES;
        const uint8_t *old = s->held[slot];
        unsigned used = 0;
        while (old && used < 6 && s->map[used] != old)
            used++;
        if (!old || used == 6)
            break;
        s->held[slot] = s->page(s->user, s->number[slot]);
        if (!s->held[slot])
            s->error = true;
    }
    s->number[slot] = (uint16_t)number;
    s->held[slot] = s->page(s->user, number);
    if (!s->held[slot])
        s->error = true;
    return s->held[slot];
}
static uint8_t rom(sms_t *s, unsigned a)
{
    const uint8_t *p = a < s->size ? page(s, a >> 13) : NULL;
    return p ? p[a & 8191] : 0xff;
}
/* Reads the first byte in a window, and remembers what lies there. */
static __attribute__((noinline)) uint8_t find(sms_t *s, unsigned a)
{
    unsigned window = a >> 13;
    if (a >= 0xc000) {
        if (s->mem & 16)
            return 255;
        s->map[window] = s->ram;
    } else if (!s->gg && (s->mem & (s->bios ? 8 : 64)))
        return 255;
    else if (a >= 0x8000 && (s->control & 8))
        s->map[window] = s->save + ((s->control & 4) << 12) + (window & 1) * 8192;
    else {
        unsigned bank = s->banks[a >> 14] & s->mask;
        /* The first 1 KiB always shows the first bank. */
        bool split = window == 0 && bank && !s->codemasters;
        if (split && a < 1024)
            bank = 0;
        unsigned at = (bank << 14) | (a & 16383);
        if (split || (at | 8191) >= s->size)
            return rom(s, at);
        const uint8_t *p = page(s, at >> 13);
        if (!p)
            return 255;
        s->map[window] = p;
    }
    return s->map[window][a & 8191];
}
uint8_t sms_read(sms_t *s, uint16_t a)
{
    const uint8_t *p = s->map[a >> 13];
    return p ? p[a & 8191] : find(s, a);
}
static void forget(sms_t *s, unsigned slot)
{
    s->map[slot * 2] = s->map[slot * 2 + 1] = NULL;
}
void sms_write(sms_t *s, uint16_t a, uint8_t v)
{
    if (a >= 0xc000) {
        if (!(s->mem & 16)) {
            s->ram[a & 8191] = v;
            s->map[a >> 13] = s->ram;
        }
        if (!s->codemasters && a >= 0xfffc) {
            if (a == 0xfffc) {
                s->control = v;
                forget(s, 2);
            } else {
                s->banks[a - 0xfffd] = v;
                forget(s, a - 0xfffd);
            }
        }
    } else if (s->codemasters && !(a & 16383)) {
        s->banks[a >> 14] = v;
        forget(s, a >> 14);
    } else if (a >= 0x8000 && (s->control & 8)) {
        uint8_t *b = &s->save[((s->control & 4) << 12) | (a & 16383)];
        if (*b != v) {
            s->dirty = true;
            *b = v;
        }
    }
}
static void prefetch(sms_t *s)
{
    s->data = s->vram[s->addr];
    s->addr = (s->addr + 1) & 16383;
}
uint8_t sms_in(sms_t *s, uint8_t p)
{
    if (!s->gg && (s->mem & 4))
        return 255;
    if (p < 64) {
        if (s->gg && p == 0)
            return (s->pad & SMS_START ? 0 : 128) | (s->japan ? 0 : 64);
        return s->gg && p <= 5 ? s->link[p - 1] : 255;
    }
    if (p < 128) {
        if (p & 1)
            return s->hcount;
        unsigned n = s->line + (s->cycles >= 212);
        if (n == (s->pal ? 313u : 262u))
            n = 0;
        if (s->pal)
            return n > (height(s) == 192 ? 242u : height(s) + 34) ? n - 57 : n;
        return n > (height(s) == 192 ? 218u : 234u) ? n - 6 : n;
    }
    if (p < 192) {
        s->second = false;
        if (p & 1) {
            uint8_t v = s->status | 31;
            s->status = 0;
            s->hint = false;
            return v;
        }
        uint8_t v = s->data;
        prefetch(s);
        return v;
    }
    unsigned io = s->io;
    if (!(p & 1)) {
        uint8_t v = ~(s->pad & 63);
        return s->japan || (io & 1) ? v : (v & ~32) | ((io & 16) << 1);
    }
    unsigned pins = s->japan ? io : io | (io >> 4);
    return (s->japan || (io & 68) ? 63 : 55) | (pins & 2 ? 64 : 0) | (pins & 8 ? 128 : 0);
}
static uint16_t color(unsigned v, unsigned bits)
{
    unsigned m = (1 << bits) - 1;
    unsigned r = ((v & m) * 31 + m / 2) / m, g = (((v >> bits) & m) * 63 + m / 2) / m,
             b = (((v >> (bits * 2)) & m) * 31 + m / 2) / m;
    return (r << 11) | (g << 5) | b;
}
void sms_out(sms_t *s, uint8_t p, uint8_t v)
{
    if (p < 64) {
        if (s->gg && p <= 6) {
            if (p == 6)
                s->psg.stereo = v;
            else if (p)
                s->link[p - 1] = v;
        } else if (p & 1) {
            if (v & ~s->io & 10) {
                unsigned h = s->cycles * 3 / 4;
                s->hcount = h > 147 ? h + 85 : h;
            }
            s->io = v;
        } else {
            s->mem = v;
            memset(s->map, 0, sizeof s->map);
        }
    } else if (p < 128) {
        sms_psg_t *g = &s->psg;
        if (v & 128)
            g->latch = (v >> 4) & 7;
        unsigned n = g->latch >> 1;
        if (g->latch & 1)
            g->vol[n] = v & 15;
        else if (n == 3) {
            g->mode = v & 7;
            g->noise = 0x8000;
        } else
            g->period[n] = (v & 128) ? (g->period[n] & 1008) | (v & 15)
                                     : (g->period[n] & 15) | ((v & 63) << 4);
    } else if (p < 192) {
        if (!(p & 1)) {
            if (s->code != 3) {
                s->vram[s->addr] = v;
                if (s->addr >> 8 == (s->vr[5] & 126u) >> 1)
                    s->marked = false;
            } else if (!s->gg)
                s->palette[s->addr & 31] = color(v, 2);
            else if (s->addr & 1)
                s->palette[(s->addr >> 1) & 31] = color(s->low | (v << 8), 4);
            else
                s->low = v;
            s->second = false;
            s->addr = (s->addr + 1) & 16383;
            s->data = v;
        } else if (!s->second) {
            s->second = true;
            s->latch = v;
        } else {
            s->second = false;
            s->code = v >> 6;
            s->addr = ((v & 63) << 8) | s->latch;
            if (s->code == 0)
                prefetch(s);
            if (s->code == 2 && (v & 15) <= 10) {
                s->vr[v & 15] = s->latch;
                if ((v & 15) < 2 || (v & 15) == 5)
                    s->marked = false; /* the height, the sizes and the sprite table */
            }
        }
    }
}
/* The PSG counts in steps of 16 clocks. Between two changes of a channel or to
 * the end of a sample nothing happens but counting, so that is done at once. */
static void audio(sms_t *s, int16_t *pcm)
{
    enum { STEP = 11025 * 16 };
    static const int volume[16] = {4096, 3254, 2584, 2053, 1631, 1295, 1029, 817,
                                   649,  516,  410,  325,  258,  205,  163,  0};
    sms_psg_t *g = &s->psg;
    unsigned clock = s->pal ? 3546893 : 3579545;
    unsigned left = (g->ticks + 228) >> 4, output = g->output;
    g->ticks = (g->ticks + 228) & 15;
    bool follows = (g->mode & 3) == 3; /* the noise follows the third tone */
    int amp[4];
    for (unsigned i = 0; i < 4; i++)
        amp[i] = i < 3 && g->period[i] < 2 ? 0
                 : volume[g->vol[i]] * ((g->stereo >> i & 1) + (g->stereo >> (i + 4) & 1));
    unsigned sample = (clock - g->phase + STEP - 1) / STEP; /* steps to its end */
    while (left) {
        unsigned quiet = left < sample ? left : sample, spins = 0;
        for (unsigned i = 0; i < 3; i++) {
            unsigned t = g->timer[i];
            if (t > 1) {
                if (t - 1 < quiet)
                    quiet = t - 1;
            } else if (g->period[i] < 2 && (i < 2 || !follows))
                spins |= 1u << i; /* it turns at every step and nobody hears it */
            else
                quiet = 0;
        }
        if (!follows && g->timer[3] <= quiet)
            quiet = g->timer[3] > 1 ? g->timer[3] - 1u : 0;
        unsigned steps = quiet ? quiet : 1;
        if (quiet) {
            for (unsigned i = 0; i < 3; i++)
                g->timer[i] = spins >> i & 1 ? g->period[i] : (uint16_t)(g->timer[i] - quiet);
            if (quiet & 1)
                output ^= spins;
            if (!follows)
                g->timer[3] -= (uint16_t)quiet;
        } else {
            bool shift = false;
            for (unsigned i = 0; i < 3; i++) {
                if (g->timer[i] <= 1) {
                    g->timer[i] = g->period[i];
                    output ^= 1u << i;
                    if (i == 2 && !(output & 4))
                        shift = true;
                } else
                    --g->timer[i];
            }
            if (!follows) {
                shift = g->timer[3] <= 1;
                if (shift)
                    g->timer[3] = (uint16_t)(32 << (g->mode & 3));
                else
                    --g->timer[3];
            }
            if (shift) {
                unsigned bit = g->noise ^ (g->mode & 4 ? g->noise >> 3 : 0);
                g->noise = (uint16_t)((g->noise >> 1) | ((bit & 1) << 15));
                output = (output & 7) | ((g->noise & 1) << 3);
            }
        }
        int level = 0;
        for (unsigned i = 0; i < 4; i++)
            level += output >> i & 1 ? amp[i] : -amp[i];
        g->sum += level * (int)steps;
        g->steps += steps;
        g->phase += steps * STEP;
        left -= steps;
        sample -= steps;
        if (!sample) {
            g->phase -= clock;
            pcm[s->samples++] = (int16_t)(g->sum / (int)(g->steps * 2));
            g->sum = 0;
            g->steps = 0;
            sample = (clock - g->phase + STEP - 1) / STEP;
        }
    }
    g->output = (uint8_t)output;
}
bool sms_init(sms_t *s, void *user, sms_page_t read_page, unsigned bytes, bool gg, bool pal)
{
    memset(s, 0, sizeof(*s));
    if (bytes < 8192 || bytes > 4194304)
        return false;
    s->user = user;
    s->page = read_page;
    s->size = bytes;
    s->cpu.sp = 0xdff0;
    s->banks[1] = 1;
    s->banks[2] = 2;
    while (((unsigned)s->mask + 1) * 16384 < bytes)
        s->mask = s->mask * 2 + 1;
    s->mem = 0xa8;
    s->io = 255;
    s->link[0] = 127;
    s->link[1] = s->link[3] = 255;
    s->vr[0] = 0x36;
    s->vr[1] = 0xa0;
    memset(s->vr + 2, 255, 5);
    s->counter = s->vr[10] = 255;
    memset(s->psg.vol, 15, 4);
    s->psg.stereo = 255;
    s->psg.noise = 0x8000;
    unsigned h = bytes >= 32768 ? 32752 : bytes >= 16384 ? 16368 : 8176;
    bool header = true;
    for (unsigned i = 0; i < 8; i++)
        if (rom(s, h + i) != (unsigned)"TMR SEGA"[i])
            header = false;
    unsigned region = header ? rom(s, h + 15) >> 4 : 0;
    s->gg = gg || (region >= 5 && region <= 7);
    s->pal = !s->gg && pal;
    s->japan = region == 3 || region == 5;
    if (bytes >= 32768) {
        unsigned a = rom(s, 0x7fe6) | (rom(s, 0x7fe7) << 8),
                 b = rom(s, 0x7fe8) | (rom(s, 0x7fe9) << 8);
        s->codemasters = a + b == 65536;
    }
    return !s->error;
}
void sms_bios(sms_t *s)
{
    s->bios = true;
    s->mem = 0xe0;
    memset(s->map, 0, sizeof s->map);
}
void sms_frame(sms_t *s, unsigned pad, sms_line_t line, int16_t *pcm)
{
    if (!s->gg && (pad & ~s->pad & SMS_START))
        s->cpu.nmi = true;
    s->pad = pad;
    s->idle = s->polls = 0;
    s->samples = 0;
    unsigned lines = s->pal ? 313 : 262;
    for (unsigned y = 0; y < lines && !s->error; y++) {
        s->line = y;
        sms_run(s, 172);
        if (y < height(s))
            sms_render(s, line);
        sms_run(s, 211);
        s->scroll = s->vr[8];
        unsigned next = y + 1 == lines ? 0 : y + 1;
        sms_run(s, 212);
        if (next > height(s))
            s->counter = s->vr[10];
        else if (s->counter == 0) {
            s->counter = s->vr[10];
            s->hint = true;
        } else
            s->counter--;
        if (next == height(s) + 1)
            s->status |= 128;
        sms_run(s, 228);
        s->cycles -= 228;
        audio(s, pcm);
    }
}
