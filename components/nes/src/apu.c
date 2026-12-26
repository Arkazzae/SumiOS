/* Four tonal/noise channels at the speaker's rate. The sequencer advances
 * once per line, timer phases once per sample. No sample playback channel. */
#include "nes_internal.h"

enum { CPU_HZ = 1789773, QUARTER_DOTS = 7457 * 3 };

static int target(const nes_channel_t *c, int index)
{
    int change = c->period >> (c->reg[1] & 7);
    return c->period + (c->reg[1] & 8 ? -change - (index == 0) : change);
}

static void half(nes_t *n)
{
    for (int i = 0; i < 4; i++) {
        nes_channel_t *c = &n->channel[i];
        if (c->length && !(c->reg[0] & (i == 2 ? 128 : 32)))
            c->length--;
        if (i >= 2)
            continue;
        int next = target(c, i);
        uint8_t sweep = c->reg[1];
        if (!c->sweep && (sweep & 128) && (sweep & 7) && c->period >= 8 && (unsigned)next < 2048)
            c->period = (uint16_t)next;
        if (!c->sweep || c->reload) {
            c->sweep = (sweep >> 4) & 7;
            c->reload = false;
        } else
            c->sweep--;
    }
}

static void quarter(nes_t *n)
{
    for (int i = 0; i < 4; i++) {
        nes_channel_t *c = &n->channel[i];
        if (i == 2) {
            if (n->reload_linear)
                n->linear = c->reg[0] & 127;
            else if (n->linear)
                n->linear--;
            if (!(c->reg[0] & 128))
                n->reload_linear = false;
        } else if (c->restart) {
            c->restart = false;
            c->divider = c->reg[0] & 15;
            c->envelope = 15;
        } else if (c->divider)
            c->divider--;
        else {
            c->divider = c->reg[0] & 15;
            if (c->envelope || (c->reg[0] & 32))
                c->envelope = (c->envelope - 1) & 15;
        }
    }
}

void nes_sound_write(nes_t *n, unsigned addr, uint8_t value)
{
    static const uint8_t lengths[] = {
        10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14,
        12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30
    };
    if (addr == 0x4015) {
        n->enabled = value;
        for (int i = 0; i < 4; i++)
            if (!(value & (1 << i)))
                n->channel[i].length = 0;
    } else if (addr == 0x4017) {
        n->sequencer = value;
        n->counter = n->elapsed = 0;
        if (value & 64)
            n->irq = false;
        if (value & 128) {
            quarter(n);
            half(n);
        }
    } else if (addr < 0x4010) {
        unsigned i = (addr >> 2) & 3;
        nes_channel_t *c = &n->channel[i];
        c->reg[addr & 3] = value;
        switch (addr & 3) {
        case 1: c->reload = true; break;
        case 2: c->period = (c->period & 0x700) | value; break;
        case 3:
            c->period = (c->period & 255) | ((value & 7) << 8);
            if (n->enabled & (1 << i))
                c->length = lengths[value >> 3];
            if (i < 2)
                c->phase = 0;
            if (i == 2)
                n->reload_linear = true;
            c->restart = true;
            break;
        }
    }
}

uint8_t nes_sound_status(nes_t *n)
{
    uint8_t v = n->irq ? 64 : 0;
    n->irq = false;
    for (int i = 0; i < 4; i++)
        if (n->channel[i].length)
            v |= 1 << i;
    return v;
}

static int volume(const nes_channel_t *c)
{
    return c->reg[0] & 16 ? c->reg[0] & 15 : c->envelope;
}

static int16_t sample(nes_t *n, int cycles)
{
    static const uint8_t duty[] = {2, 6, 30, 249};
    static const uint16_t periods[] = {
        4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068
    };
    int total = 0;
    for (int i = 0; i < 2; i++) {
        nes_channel_t *c = &n->channel[i];
        if (!c->length || c->period < 8 || target(c, i) > 2047)
            continue;
        c->timer -= cycles;
        while (c->timer <= 0) {
            c->timer += (c->period + 1) * 2;
            c->phase = (c->phase + 1) & 7;
        }
        if (duty[c->reg[0] >> 6] & (1 << c->phase))
            total += volume(c) * 400;
    }
    nes_channel_t *tri = &n->channel[2];
    if (tri->length && n->linear && tri->period > 1) {
        tri->timer -= cycles;
        while (tri->timer <= 0) {
            tri->timer += tri->period + 1;
            tri->phase = (tri->phase + 1) & 31;
        }
        total += (tri->phase < 16 ? 15 - tri->phase : tri->phase - 16) * 480;
    }
    nes_channel_t *noise = &n->channel[3];
    if (noise->length) {
        noise->timer -= cycles;
        while (noise->timer <= 0) {
            noise->timer += periods[noise->reg[2] & 15];
            int tap = noise->reg[2] & 128 ? 6 : 1;
            int bit = (n->noise ^ (n->noise >> tap)) & 1;
            n->noise = (n->noise >> 1) | (bit << 14);
        }
        if (!(n->noise & 1))
            total += volume(noise) * 300;
    }
    n->dc += total - (n->dc >> 6);
    return (int16_t)(total - (n->dc >> 6));
}

void nes_sound_tick(nes_t *n, unsigned dots, int16_t *pcm, size_t *count)
{
    n->elapsed += dots;
    if (n->elapsed >= QUARTER_DOTS) {
        n->elapsed -= QUARTER_DOTS;
        bool five = n->sequencer & 128;
        unsigned index = ++n->counter;
        if (!five || index != 4)
            quarter(n);
        if (index == 2 || index == (five ? 5u : 4u)) {
            half(n);
            if (index != 2) {
                n->counter = 0;
                if (!(n->sequencer & 192))
                    n->irq = true;
            }
        }
    }
    n->sample_clock += dots * NES_RATE;
    if (n->sample_clock >= 3 * CPU_HZ) {
        n->sample_clock -= 3 * CPU_HZ;
        n->sample_phase += CPU_HZ;
        int16_t out = sample(n, (int)(n->sample_phase / NES_RATE));
        n->sample_phase %= NES_RATE;
        if (pcm)
            pcm[*count] = out;
        (*count)++;
    }
}
