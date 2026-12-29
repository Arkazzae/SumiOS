/* Six 32-step waves with direct D/A and noise, mixed to the speaker. */
#include "internal.h"
void pce_audio_write(pce_t *p, unsigned r, uint8_t v)
{
    if (r == 0)
        p->selected = v & 7;
    if (r == 1)
        p->pan = v;
    if (p->selected >= 6)
        return;
    pce_voice_t *c = p->voice + p->selected;
    switch (r) {
    case 2:
        c->freq = (c->freq & 3840) | v;
        break;
    case 3:
        c->freq = (c->freq & 255) | ((v & 15) << 8);
        break;
    case 4:
        if (c->control & ~v & 64)
            c->index = 0;
        if (v & ~c->control & 128)
            c->phase = 0;
        c->control = v;
        break;
    case 5:
        c->pan = v;
        break;
    case 6:
        if (c->control & 64)
            c->dda = v & 31;
        else {
            c->wave[c->index] = v & 31;
            if (!(c->control & 128))
                c->index = (c->index + 1) & 31;
        }
        break;
    case 7:
        c->noise = v;
        break;
    }
}
void pce_audio_line(pce_t *p, int16_t *pcm)
{
    p->phase += 1365 * 11025;
    if (p->phase < 21477270)
        return;
    p->phase -= 21477270;
    int sample = 0;
    for (unsigned i = 0; i < 6; i++) {
        pce_voice_t *c = p->voice + i;
        if (!(c->control & 128))
            continue;
        int v = c->dda;
        if (!(c->control & 64)) {
            bool noise = i >= 4 && (c->noise & 128);
            unsigned period = (noise     ? (32 - (c->noise & 31)) * 32
                               : c->freq ? c->freq
                                         : 4096) *
                              11025;
            c->phase += 3579545;
            unsigned ticks = c->phase / period;
            c->phase -= ticks * period;
            if (noise) {
                if (!c->seed)
                    c->seed = 1;
                while (ticks--) {
                    unsigned b = c->seed ^ (c->seed >> 3);
                    c->seed = (c->seed >> 1) | ((b & 1) << 17);
                }
                v = c->seed & 1 ? 31 : 0;
            } else {
                c->index = (c->index + ticks) & 31;
                v = c->wave[c->index];
            }
        }
        unsigned pan = (c->pan & 15) * (p->pan & 15) + (c->pan >> 4) * (p->pan >> 4);
        int level = c->control & 31;
        sample += (v - 16) * level * level * (int)pan / 1440;
    }
    pcm[p->samples++] = sample;
}
