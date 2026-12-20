#include "audio/mp3.h"

#include <string.h>

#include "mp3_internal.h"

/* The decoder gives its first sample this late, ISO/IEC 11172-3 annex C. Encoders count on it. */
#define DECODER_DELAY 529

/* Version, layer and sampling rate must match from one frame to the next. */
#define SAME_STREAM 0xfffe0c00u

static const uint16_t kbps_table[2][15] = {
    {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320},
    {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160},
};

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t rate_of(int rate)
{
    static const uint16_t base[3] = {44100, 48000, 32000};
    return base[rate % 3] >> rate / 3;
}

static int kbps_of(uint32_t h)
{
    return kbps_table[(h >> 19 & 3) != 3][h >> 12 & 15];
}

/* Layer III only. Free format and reserved values are refused. */
static bool header(uint32_t h, mp3_frame_t *f)
{
    int version = h >> 19 & 3, bitrate = h >> 12 & 15, rate = h >> 10 & 3;
    if ((h & 0xffe60000) != 0xffe20000 || version == 1 || !bitrate || bitrate == 15 || rate == 3)
        return false;
    f->version = (uint8_t)(version == 3 ? 0 : version == 2 ? 1 : 2);
    f->rate = (uint8_t)(3 * f->version + rate);
    f->mode = (uint8_t)(h >> 6 & 3);
    f->channels = f->mode == 3 ? 1 : 2;
    f->mode_ext = (uint8_t)(h >> 4 & 3);
    f->crc = h >> 16 & 1 ? 0 : 2;
    f->size =
        (uint16_t)((f->version ? 72000 : 144000) * kbps_of(h) / rate_of(f->rate) + (h >> 9 & 1));
    return true;
}

static int samples_of(const mp3_frame_t *f)
{
    return f->version ? 576 : 1152;
}

/* Length of an ID3v2 tag at p, 0 if there is none. */
static uint32_t id3(const uint8_t *p)
{
    if (memcmp(p, "ID3", 3) || p[3] == 0xff || p[4] == 0xff || (p[6] | p[7] | p[8] | p[9]) & 0x80)
        return 0;
    uint32_t n = (uint32_t)p[6] << 21 | (uint32_t)p[7] << 14 | (uint32_t)p[8] << 7 | p[9];
    return 10 + n + (p[5] & 0x10 ? 10 : 0);
}

static void reset(mp3_t *m)
{
    m->stored = 0;
    m->slot = MP3_SLOTS - 15;
    memset(m->overlap, 0, sizeof m->overlap);
    memset(m->v, 0, sizeof m->v);
}

void mp3_init(mp3_t *m)
{
    memset(m, 0, sizeof *m);
    m->left = UINT32_MAX;
    reset(m);
}

static bool xing(const uint8_t *p, const uint8_t *end)
{
    return end - p >= 8 && (!memcmp(p, "Xing", 4) || !memcmp(p, "Info", 4));
}

/* The Xing or Info frame that LAME and others put first. Returns false for a frame of audio. */
static bool info_frame(mp3_t *m, const uint8_t *in, const mp3_frame_t *f)
{
    int side = f->version ? (f->channels == 1 ? 9 : 17) : (f->channels == 1 ? 17 : 32);
    const uint8_t *p = in + 4 + side, *end = in + f->size;
    /* LAME leaves the CRC out of the offset, others may not. */
    if (!xing(p, end))
        p += f->crc;
    if (!xing(p, end))
        return false;
    mp3_info_t *info = &m->info;
    bool vbr = !memcmp(p, "Xing", 4);
    uint32_t flags = be32(p + 4);
    p += 8;
    if (flags & 1 && end - p >= 4) {
        info->frames = be32(p);
        p += 4;
    }
    if (flags & 2 && end - p >= 4) {
        info->bytes = be32(p);
        p += 4;
    }
    if (flags & 4 && end - p >= 100) {
        /* At a constant bit rate, arithmetic finds frames better. */
        if (vbr)
            memcpy(info->toc, p, 100);
        p += 100;
    }
    if (flags & 8)
        p += 4;
    /* The LAME tag: a name of 9 bytes, then delay and padding of 12 bits each at 21. */
    if (end - p >= 24 && (!memcmp(p, "LAME", 4) || !memcmp(p, "Lav", 3))) {
        info->delay = (uint16_t)(p[21] << 4 | p[22] >> 4);
        info->padding = (uint16_t)((p[22] & 15) << 8 | p[23]);
        m->trim = info->delay + DECODER_DELAY;
        uint64_t total = (uint64_t)info->frames * (uint32_t)samples_of(f);
        if (info->frames && total > (uint64_t)info->delay + info->padding)
            m->left = (uint32_t)(total - info->delay - info->padding);
    }
    return true;
}

enum { NOTHING, FRAME, TAG, MORE };

/* Finds the next frame or tag and sets *at to where it starts, or to the bytes that can go when
 * there is neither. Sets *f for a frame. */
static int find(const mp3_t *m, const uint8_t *in, size_t size, bool end, mp3_frame_t *f,
                size_t *at)
{
    for (size_t o = 0; o + 4 <= size; o++) {
        *at = o;
        if (o + 10 <= size && id3(in + o))
            return TAG;
        uint32_t h = be32(in + o);
        if (!header(h, f))
            continue;
        bool in_sync = m->header && !((h ^ m->header) & SAME_STREAM);
        mp3_frame_t next;
        if (o + f->size + 4 <= size) {
            uint32_t h2 = be32(in + o + f->size);
            if (in_sync || (header(h2, &next) && !((h ^ h2) & SAME_STREAM)))
                return FRAME;
        } else if (!end) {
            return MORE;
        } else if (o + f->size <= size && in_sync) {
            return FRAME;
        }
    }
    *at = end ? size : size > 3 ? size - 3 : 0;
    return NOTHING;
}

int mp3_decode(mp3_t *m, const uint8_t *in, size_t size, bool end, int16_t *pcm, size_t *used)
{
    mp3_frame_t f;
    size_t o;
    int kind = find(m, in, size, end, &f, &o);
    *used = o;
    if (o) {
        m->header = 0;
        m->pos += (uint32_t)o;
        return 0;
    }
    if (kind == TAG) {
        *used = id3(in);
        m->pos += (uint32_t)*used;
        return 0;
    }
    if (kind != FRAME)
        return 0;

    uint32_t h = be32(in), at = m->pos;
    *used = f.size;
    m->pos += f.size;
    if (!m->started) {
        m->started = true;
        m->audio = at;
        if (info_frame(m, in, &f))
            m->info_size = f.size;
    }
    /* The Info frame holds no sound, also when a seek lands on it. */
    if (at == m->audio && m->info_size)
        return 0;
    if (!m->header)
        m->stored = 0;
    else if ((h ^ m->header) & SAME_STREAM)
        reset(m);
    /* What the Info frame said is about another stream. */
    if (m->rate && m->rate != rate_of(f.rate))
        m->left = UINT32_MAX;
    m->header = h;
    m->rate = rate_of(f.rate);
    m->kbps = (uint16_t)kbps_of(h);

    int n = samples_of(&f);
    if (!mp3_layer3(m, &f, in, pcm)) {
        memset(pcm, 0, (size_t)n * sizeof *pcm);
        memset(m->overlap, 0, sizeof m->overlap);
        memset(m->v, 0, sizeof m->v);
    }
    uint32_t skip = m->trim < (uint32_t)n ? m->trim : (uint32_t)n;
    uint32_t give = (uint32_t)n - skip < m->left ? (uint32_t)n - skip : m->left;
    m->trim -= skip;
    if (m->left != UINT32_MAX)
        m->left -= give;
    if (skip && give)
        memmove(pcm, pcm + skip, give * sizeof *pcm);
    return (int)give;
}

uint32_t mp3_seek(mp3_t *m, uint32_t sample)
{
    const mp3_info_t *info = &m->info;
    if (!m->rate)
        return m->pos;
    uint32_t spf = m->rate < 32000 ? 576 : 1152,
             lead = info->delay ? info->delay + DECODER_DELAY : 0;
    uint32_t size = spf * 125 * m->kbps / m->rate, early = 2 + 511 / size;
    uint64_t at = (uint64_t)sample + lead, pos;
    /* Start early: the reservoir needs the frames before, then a frame fills the overlap. */
    uint32_t frame = at / spf > early ? (uint32_t)(at / spf) - early : 0;
    if (info->toc[99] && info->frames && info->bytes) {
        uint32_t x = (uint32_t)((uint64_t)frame * 25600 / info->frames);
        uint32_t i = x >> 8 < 99 ? x >> 8 : 99, part = x & 255;
        uint32_t a = info->toc[i], b = i < 99 ? info->toc[i + 1] : 256;
        pos = (uint64_t)(a * (256 - part) + b * part) * info->bytes >> 16;
    } else {
        /* A constant bit rate: frame k starts at k times the average size, or a byte later. */
        pos = m->info_size + (uint64_t)frame * spf * 125 * m->kbps / m->rate;
    }
    reset(m);
    m->header = 0;
    m->pos = m->audio + (uint32_t)pos;
    m->trim = (uint32_t)(at - (uint64_t)frame * spf);
    m->left = UINT32_MAX;
    uint64_t total = (uint64_t)info->frames * spf;
    if (lead && total > (uint64_t)info->delay + info->padding + sample)
        m->left = (uint32_t)(total - info->delay - info->padding - sample);
    return m->pos;
}

uint32_t mp3_duration(const mp3_t *mp3, uint32_t size)
{
    const mp3_info_t *i = &mp3->info;
    if (!mp3->rate)
        return 0;
    if (i->frames) {
        int64_t samples = (int64_t)i->frames * (mp3->rate >= 32000 ? 1152 : 576);
        samples -= i->delay + i->padding;
        return samples > 0 ? (uint32_t)(samples / mp3->rate) : 0;
    }
    if (size <= mp3->audio || !mp3->kbps)
        return 0;
    return (uint32_t)((uint64_t)(size - mp3->audio) * 8 / (mp3->kbps * 1000u));
}
