#include "internal.h"

/* A phase accumulator per channel. Pitch changes only at note boundaries. */
static void note(p8_t *p, p8_voice_t *v)
{
    const uint8_t *fx = p->ram + 0x3200 + v->id * 68;
    if (v->loop && fx[66] < fx[67] && fx[67] <= 32 && v->note >= fx[67])
        v->note = fx[66];
    if (v->note >= v->end) {
        v->id = -1;
        return;
    }
    unsigned key = fx[2 * v->note] & 63;
    v->step = (uint32_t)(65.40639f * (4294967296.0f / P8_RATE) * powf(2.0f, key / 12.0f));
    v->length = v->samples = max(1, fx[65]) * P8_RATE / 120;
}

void p8_sfx(p8_t *p, int id, int channel, int offset, int length)
{
    if (channel < -2 || channel > 3 || id < -2 || id > 63)
        return;
    if (id < 0 || channel == -2) {
        for (int i = 0; i < 4; i++) {
            p8_voice_t *v = &p->voice[i];
            if (channel == i || channel == -1 || (channel == -2 && v->id == id)) {
                if (id == -2)
                    v->loop = false;
                else
                    v->id = -1;
            }
        }
        return;
    }
    if (channel == -1) {
        channel = 0;
        for (int i = 3; i >= 0; i--)
            if (p->voice[i].id < 0 || p->voice[i].id == id)
                channel = i;
    }
    p8_voice_t *v = &p->voice[channel];
    offset = bound(offset, 0, 32);
    *v = (p8_voice_t){.id = id,
                      .note = offset,
                      .noise = 1,
                      .loop = length <= 0,
                      .end = length > 0 ? min(32, offset + length) : 32};
    note(p, v);
}

void p8_music(p8_t *p, int pattern)
{
    for (int i = 0; i < 4; i++)
        if (p->voice[i].music)
            p->voice[i].id = -1;
    p->pattern = -1;
    if ((unsigned)pattern >= 64)
        return;
    p->pattern = pattern;
    p->music_left = 0;
    for (int i = 0; i < 4; i++) {
        int id = p->ram[0x3100 + pattern * 4 + i] & 127;
        if (id >= 64)
            continue;
        p8_sfx(p, id, i, 0, 0);
        p->voice[i].music = true;
        p->music_left = max(p->music_left, 32 * p->voice[i].length);
    }
    if (!p->music_left)
        p->pattern = -1;
}

static int sample(p8_t *p, p8_voice_t *v)
{
    if (v->id < 0)
        return 0;
    const uint8_t *a = p->ram + 0x3200 + v->id * 68 + 2 * v->note;
    int wave = (a[0] >> 6) | ((a[1] & 1) << 2), volume = (a[1] >> 1) & 7, effect = (a[1] >> 4) & 7;
    uint32_t step = v->step;
    if (effect == 3)
        step = (uint64_t)step * v->samples / v->length;
    v->phase += step;
    int x = v->phase >> 23;
    int triangle = x < 256 ? 2 * x - 256 : 767 - 2 * x;
    int y = triangle;
    switch (wave) {
    case 1:
        y = x < 448 ? x * 8 / 7 - 256 : 255 - (x - 448) * 8;
        break;
    case 2:
        y = x - 256;
        break;
    case 3:
        y = x < 256 ? 180 : -180;
        break;
    case 4:
        y = x < 128 ? 240 : -80;
        break;
    case 5:
        y = triangle / 2 + ((x * 2 & 511) - 256) / 2;
        break;
    case 6:
        if (v->phase < step)
            v->noise = v->noise * 1664525u + 1013904223u;
        y = (int)(v->noise >> 23) - 256;
        break;
    case 7:
        y = (triangle + (int)((v->phase + v->phase / 64) >> 23) - 256) / 2;
        break;
    }
    y *= volume * 3;
    if (effect == 4)
        y = y * (v->length - v->samples) / v->length;
    if (effect == 5)
        y = y * v->samples / v->length;
    if (!--v->samples) {
        v->note++;
        note(p, v);
    }
    return y;
}

void p8_audio(p8_t *p, int16_t *out, int samples)
{
    for (int j = 0; j < samples; j++) {
        int mix = 0;
        for (int i = 0; i < 4; i++)
            mix += sample(p, &p->voice[i]);
        if (out)
            out[j] = (int16_t)mix;
        if (p->pattern >= 0 && !--p->music_left) {
            int n = p->pattern;
            const uint8_t *patterns = p->ram + 0x3100;
            if (patterns[n * 4 + 2] & 128)
                n = -1;
            else if (patterns[n * 4 + 1] & 128) {
                while (n && !(patterns[n * 4] & 128))
                    n--;
            } else
                n++;
            p8_music(p, n);
        }
    }
}
