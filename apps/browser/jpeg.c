/* Photos of a page, after ITU T.81: Huffman codes, 8-bit samples, grey, RGB or YCbCr.
 *
 * Each block of 64 samples is made at 1, 2, 4 or 8 samples across, whichever still leaves about two
 * of them for a pixel, so a large photo costs little more than its codes. The colours have their
 * own scans and sizes and go to the canvas one after the other.
 *
 * A progressive file tells every block again and again, a little better each time. The first values
 * of the details are enough for a small screen, so the scans that have them are read side by side
 * and no picture has to be kept. The rest of the file is never read, and mostly not even fetched.
 */
#include <string.h>

#include "decode.h"

enum { WALK_PER_STEP = 16384, WORK_PER_STEP = 24000 };

static const uint8_t zigzag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

/* 4096 C(u)/2 cos((2x + 1) u pi / 16), with C(0) = 1/sqrt(2) and C(u) = 1 otherwise. Every second
 * column of the upper half is the same for 4 samples, every fourth one for 2. */
static const int16_t waves[8][8] = {
    {1448, 2009, 1892, 1703, 1448, 1138, 784, 400},
    {1448, 1703, 784, -400, -1448, -2009, -1892, -1138},
    {1448, 1138, -784, -2009, -1448, 400, 1892, 1703},
    {1448, 400, -1892, -1138, 1448, 1703, -784, -2009},
    {1448, -400, -1892, 1138, 1448, -1703, -784, 2009},
    {1448, -1138, -784, 2009, -1448, -400, 1892, -1703},
    {1448, -1703, 784, 400, -1448, 2009, -1892, 1138},
    {1448, -2009, 1892, -1703, 1448, -1138, 784, -400},
};

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static uint32_t position(const input_t *in)
{
    return in->next - (uint32_t)(in->end - in->at);
}

/* --- Bits of a scan --- */

static void fill(photo_scan_t *s)
{
    while (s->count <= 24) {
        unsigned b = 0;
        if (!s->marker) {
            b = input_byte(&s->in);
            if (b == 0xFF) {
                unsigned m = input_byte(&s->in);
                while (m == 0xFF && !s->in.failed)
                    m = input_byte(&s->in);
                if (m) {
                    s->marker = true;
                    s->seen = (uint8_t)m;
                    b = 0;
                }
            }
            if (s->in.failed) {
                s->marker = true;
                s->seen = 0;
                b = 0;
            }
        }
        s->bits |= (uint32_t)b << (24 - s->count);
        s->count = (uint8_t)(s->count + 8);
    }
}

/* At most 16. */
static unsigned take(photo_scan_t *s, unsigned n)
{
    if (!n)
        return 0;
    fill(s);
    unsigned v = s->bits >> (32 - n);
    s->bits <<= n;
    s->count = (uint8_t)(s->count - n);
    return v;
}

static int number(photo_scan_t *s, unsigned n)
{
    int v = (int)take(s, n);
    /* The upper half of the range is positive, the lower half stands for negative values. */
    return n && v < 1 << (n - 1) ? v - (1 << n) + 1 : v;
}

static int decode(photo_scan_t *s, const huffman_t *t)
{
    fill(s);
    unsigned f = t->fast[s->bits >> 24];
    if (f) {
        s->bits <<= f >> 8;
        s->count = (uint8_t)(s->count - (f >> 8));
        return f & 255;
    }
    unsigned code = 0, first = 0, index = 0;
    for (unsigned len = 1; len <= 16; len++) {
        code |= s->bits >> (32 - len) & 1;
        unsigned n = t->count[len];
        if (code - first < n) {
            s->bits <<= len;
            s->count = (uint8_t)(s->count - len);
            return t->symbol[index + code - first];
        }
        index += n;
        first = (first + n) << 1;
        code <<= 1;
    }
    return -1;
}

static bool build(huffman_t *t)
{
    memset(t->fast, 0, sizeof t->fast);
    unsigned code = 0, k = 0;
    for (unsigned len = 1; len <= 16; len++) {
        for (unsigned i = 0; i < t->count[len]; i++, k++, code++) {
            if (code >= 1u << len)
                return false;
            if (len <= 8)
                for (unsigned j = 0; j < 1u << (8 - len); j++)
                    t->fast[(code << (8 - len)) + j] = (uint16_t)(len << 8 | t->symbol[k]);
        }
        code <<= 1;
    }
    return true;
}

/* Every `restart` units the coder starts again after an RST marker. */
static void restart(photo_t *p, photo_scan_t *s)
{
    if (!p->restart)
        return;
    if (!s->restart_left) {
        s->bits = 0;
        s->count = 0;
        s->empty = 0;
        if (!s->marker) {
            /* Not reached yet: look a little further. */
            for (int i = 0; i < 64 && !s->in.failed; i++) {
                if (input_byte(&s->in) != 0xFF)
                    continue;
                unsigned m = input_byte(&s->in);
                if (m >= 0xD0 && m <= 0xD7)
                    break;
            }
        } else if (s->seen >= 0xD0 && s->seen <= 0xD7) {
            s->marker = false;
        }
        for (int c = 0; c < s->comps; c++)
            if (!p->progressive || p->part[s->comp[c]].dc - 1 == s - p->scan)
                p->part[s->comp[c]].last_dc = 0;
        s->restart_left = p->restart;
    }
    s->restart_left--;
}

/* --- Blocks --- */

static bool mean_value(photo_t *p, photo_scan_t *s, int c, int *out)
{
    photo_part_t *k = &p->part[s->comp[c]];
    int size = decode(s, &p->table[s->dc[c]]);
    if (size < 0 || size > 15)
        return false;
    k->last_dc = clamp(k->last_dc + number(s, (unsigned)size), -4096, 4096);
    *out = clamp(k->last_dc * (1 << s->shift), -4096, 4096);
    return true;
}

/* The other values of a block, those that `scale` samples can show. */
static bool details(photo_t *p, photo_scan_t *s, int c, int32_t *value, bool *flat)
{
    const photo_part_t *k = &p->part[s->comp[c]];
    const uint16_t *q = p->quant[k->q];
    const huffman_t *table = &p->table[s->ac[c]];
    if (s->empty) {
        s->empty--;
        return true;
    }
    for (int i = s->first; i <= s->last;) {
        int symbol = decode(s, table);
        if (symbol < 0)
            return false;
        unsigned run = (unsigned)symbol >> 4, size = symbol & 15;
        if (!size) {
            if (run == 15) {
                i += 16;
                continue;
            }
            if (p->progressive)
                s->empty = (uint16_t)((1u << run) - 1 + take(s, run));
            break;
        }
        i += (int)run;
        if (i > s->last)
            return false;
        int v = number(s, size), at = zigzag[i];
        if (at % 8 < k->scale && at / 8 < k->scale) {
            /* Of a value without its last bits, the middle of what it may be. */
            int half = s->shift ? (v > 0) - (v < 0) : 0;
            v = clamp((v * 2 + half) * (1 << s->shift) / 2, -32767, 32767);
            value[at] = clamp(v * (int32_t)q[i], -32767, 32767);
            *flat = false;
        }
        i++;
    }
    return true;
}

/* n x n samples from the n x n lowest frequencies, which is the block made smaller. */
static void samples(const int32_t *value, int n, bool flat, uint8_t *out)
{
    if (flat) {
        memset(out, clamp(((value[0] + 4) >> 3) + 128, 0, 255), (size_t)(n * n));
        return;
    }
    int32_t half[64];
    int apart = 8 / n;
    for (int v = 0; v < n; v++) {
        const int32_t *f = value + v * 8;
        for (int x = 0; x < n; x++) {
            int32_t sum = 0;
            for (int u = 0; u < n; u++)
                if (f[u])
                    sum += waves[x][u * apart] * f[u];
            half[v * 8 + x] = clamp((sum + 2048) >> 12, -65536, 65536);
        }
    }
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            int32_t sum = 0;
            for (int v = 0; v < n; v++)
                sum += waves[y][v * apart] * half[v * 8 + x];
            out[y * n + x] = (uint8_t)clamp(((sum + 2048) >> 12) + 128, 0, 255);
        }
}

static void place(photo_t *p, int c, int bx, int by, const int32_t *value, bool flat)
{
    int n = p->part[c].scale;
    uint8_t out[64];
    samples(value, n, flat, out);
    for (int y = 0; y < n; y++)
        canvas_add(&p->canvas, c, bx * n, by * n + y, out + y * n, n, 1);
}

/* One block of a baseline scan, or the mean value of a progressive one. */
static bool block(photo_t *p, photo_scan_t *s, int c, int bx, int by)
{
    const photo_part_t *k = &p->part[s->comp[c]];
    int32_t value[64];
    int mean;
    if (!mean_value(p, s, c, &mean))
        return false;
    if (p->progressive) {
        p->mean[k->row + by % k->v * p->across * k->h + bx] = (int16_t)mean;
        return true;
    }
    bool flat = true;
    memset(value, 0, sizeof value);
    value[0] = clamp(mean * p->quant[k->q][0], -32767, 32767);
    if (!details(p, s, c, value, &flat))
        return false;
    place(p, s->comp[c], bx, by, value, flat);
    return true;
}

/* A row of units of a scan: of all its colours together, or of the blocks of one. */
static bool scan_row(photo_t *p, photo_scan_t *s)
{
    if (s->comps > 1) {
        for (int x = 0; x < p->across; x++) {
            restart(p, s);
            for (int c = 0; c < s->comps; c++) {
                const photo_part_t *k = &p->part[s->comp[c]];
                for (int i = 0; i < k->h * k->v; i++)
                    if (!block(p, s, c, x * k->h + i % k->h, p->row * k->v + i / k->h))
                        return false;
            }
        }
        return true;
    }
    const photo_part_t *k = &p->part[s->comp[0]];
    for (int y = p->row * k->v; y < (p->row + 1) * k->v && y < k->bh; y++)
        for (int x = 0; x < k->bw; x++) {
            restart(p, s);
            if (!block(p, s, 0, x, y))
                return false;
        }
    return true;
}

/* The details of a colour of a progressive photo over its mean values. */
static bool refined_row(photo_t *p, int c)
{
    photo_part_t *k = &p->part[c];
    for (int y = p->row * k->v; y < (p->row + 1) * k->v && y < k->bh; y++)
        for (int x = 0; x < k->bw; x++) {
            int32_t value[64];
            bool flat = true;
            memset(value, 0, sizeof value);
            int mean = p->mean[k->row + y % k->v * p->across * k->h + x];
            int half = p->scan[k->dc - 1].shift ? 1 : 0;
            value[0] = clamp((mean * 2 + half) * p->quant[k->q][0] / 2, -32767, 32767);
            for (int i = 0; i < 2 && k->ac[i]; i++) {
                photo_scan_t *s = &p->scan[k->ac[i] - 1];
                restart(p, s);
                if (!details(p, s, 0, value, &flat))
                    return false;
            }
            place(p, c, x, y, value, flat);
        }
    return true;
}

/* --- Markers --- */

static unsigned word(input_t *in)
{
    unsigned hi = input_byte(in);
    return hi << 8 | input_byte(in);
}

static flow_t frame(photo_t *p, uint8_t marker, uint32_t n)
{
    input_t *in = &p->head;
    if (p->width || input_byte(in) != 8)
        return FAILED;
    p->height = (uint16_t)word(in);
    p->width = (uint16_t)word(in);
    p->comps = input_byte(in);
    if (!p->width || !p->height || p->width > PICTURE_MAX || p->height > PICTURE_MAX ||
        (p->comps != 1 && p->comps != 3) || n != 6u + 3u * p->comps)
        return FAILED;
    p->progressive = marker == 0xC2;
    p->hmax = p->vmax = 1;
    for (int c = 0; c < p->comps; c++) {
        photo_part_t *k = &p->part[c];
        k->id = input_byte(in);
        unsigned hv = input_byte(in);
        k->q = input_byte(in);
        k->h = (uint8_t)(hv >> 4);
        k->v = (uint8_t)(hv & 15);
        if (p->comps == 1)
            k->h = k->v = 1;
        if (k->q > 3 || k->h < 1 || k->h > 2 || k->v < 1 || k->v > 2)
            return FAILED;
        if (k->h > p->hmax)
            p->hmax = k->h;
        if (k->v > p->vmax)
            p->vmax = k->v;
    }
    p->across = (uint16_t)((p->width + 8 * p->hmax - 1) / (8 * p->hmax));
    p->down = (uint16_t)((p->height + 8 * p->vmax - 1) / (8 * p->vmax));
    int w = p->width, h = p->height;
    picture_fit(&w, &h, p->job->w, p->job->h);
    if (!canvas_start(&p->canvas, p->sum, PHOTO_ROWS, w, h))
        return FAILED;
    p->canvas.photo = true;
    p->canvas.grey = p->comps == 1;
    p->canvas.luma = p->comps == 3 && !(p->part[0].id == 'R' && p->part[1].id == 'G');
    unsigned row = 0;
    for (int c = 0; c < p->comps; c++) {
        photo_part_t *k = &p->part[c];
        int sw = (p->width * k->h + p->hmax - 1) / p->hmax;
        int sh = (p->height * k->v + p->vmax - 1) / p->vmax;
        k->bw = (uint16_t)((sw + 7) / 8);
        k->bh = (uint16_t)((sh + 7) / 8);
        /* The eye wants less of the two colours than of the light. */
        int want = c && p->canvas.luma ? 8 * w : 16 * w;
        for (k->scale = 1; k->scale < 8 && sw * k->scale < want;)
            k->scale = (uint8_t)(k->scale * 2);
        canvas_plane(&p->canvas, c, (sw * k->scale + 7) / 8, (sh * k->scale + 7) / 8);
        k->row = (uint16_t)row;
        row += (unsigned)(p->across * k->h * k->v);
    }
    return in->failed || (p->progressive && row > PHOTO_BLOCKS) ? FAILED : GOES_ON;
}

static bool in_use(const photo_t *p, int slot)
{
    for (int i = 0; i < p->scans; i++)
        for (int c = 0; c < p->scan[i].comps; c++)
            if (p->scan[i].dc[c] == slot || p->scan[i].ac[c] == slot)
                return true;
    return false;
}

static flow_t tables(photo_t *p, uint32_t n)
{
    input_t *in = &p->head;
    while (n) {
        if (n < 17)
            return FAILED;
        unsigned which = input_byte(in), kind = which >> 4, place = which & 15;
        if (kind > 1 || place > 3)
            return FAILED;
        int slot = p->current[kind][place] - 1;
        if (slot < 0 || in_use(p, slot)) {
            if (p->tables == PHOTO_TABLES)
                return FAILED;
            slot = p->tables++;
        }
        huffman_t *t = &p->table[slot];
        unsigned total = 0;
        t->count[0] = 0;
        for (int len = 1; len <= 16; len++)
            total += t->count[len] = input_byte(in);
        if (total > 256 || n < 17 + total)
            return FAILED;
        for (unsigned i = 0; i < total; i++)
            t->symbol[i] = input_byte(in);
        if (!build(t))
            return FAILED;
        p->current[kind][place] = (uint8_t)(slot + 1);
        n -= 17 + total;
    }
    return in->failed ? FAILED : GOES_ON;
}

static flow_t quant(photo_t *p, uint32_t n)
{
    input_t *in = &p->head;
    while (n) {
        unsigned which = input_byte(in), wide = which >> 4, place = which & 15;
        unsigned size = 1 + 64 * (wide + 1);
        if (wide > 1 || place > 3 || n < size)
            return FAILED;
        for (int i = 0; i < 64; i++)
            p->quant[place][i] = (uint16_t)(wide ? word(in) : input_byte(in));
        p->known |= (uint8_t)(1 << place);
        n -= size;
    }
    return in->failed ? FAILED : GOES_ON;
}

/* The details often come in two parts. The eye does without the second one of a colour, and so do
 * the 4 samples of a small block. */
static bool wants_more(const photo_t *p, int c)
{
    const photo_part_t *k = &p->part[c];
    if (!p->progressive || k->scale == 1 || k->ac[1])
        return false;
    return !k->ac[0] || (!c && k->scale > 2 && p->scan[k->ac[0] - 1].last < 63);
}

/* Every colour has its mean values, and with `all` also its details. */
static bool covered(const photo_t *p, bool all)
{
    for (int c = 0; c < p->comps; c++)
        if (!p->part[c].dc || (all && wants_more(p, c)))
            return false;
    return p->comps > 0;
}

static flow_t scan_header(photo_t *p, uint32_t n)
{
    input_t *in = &p->head;
    unsigned count = input_byte(in);
    if (!p->width || count < 1 || count > 3 || n != 4 + 2 * count)
        return FAILED;
    uint8_t comp[3], dc[3], ac[3], mine = 0;
    for (unsigned i = 0; i < count; i++) {
        unsigned id = input_byte(in), which = input_byte(in), c = 0;
        while (c < p->comps && p->part[c].id != id)
            c++;
        if (c == p->comps || mine & 1 << c || which >> 4 > 3 || (which & 15) > 3)
            return FAILED;
        mine |= (uint8_t)(1 << c);
        comp[i] = (uint8_t)c;
        dc[i] = (uint8_t)(p->current[0][which >> 4] - 1);
        ac[i] = (uint8_t)(p->current[1][which & 15] - 1);
    }
    unsigned start = input_byte(in), end = input_byte(in), step = input_byte(in);
    if (in->failed)
        return FAILED;
    bool mean = !start, fine = !p->progressive || start;
    if (!p->progressive && (start || end != 63 || step))
        return FAILED;
    p->skipping = true;
    if (step >> 4)
        return GOES_ON; /* A correction of values that are good enough. */
    if (end > 63 || end < start || (step & 15) > 13 || (!mean && count > 1))
        return FAILED;
    for (unsigned i = 0; i < count; i++) {
        const photo_part_t *k = &p->part[comp[i]];
        int next = k->ac[0] ? p->scan[k->ac[0] - 1].last + 1 : 1;
        if (mean ? k->dc != 0 : !wants_more(p, comp[i]) || (int)start != next)
            return GOES_ON; /* Once is enough. */
        if ((mean && dc[i] >= PHOTO_TABLES) || (fine && ac[i] >= PHOTO_TABLES))
            return FAILED;
    }
    if (p->scans == PHOTO_SCANS)
        return FAILED;
    photo_scan_t *s = &p->scan[p->scans++];
    for (unsigned i = 0; i < count; i++) {
        s->comp[i] = comp[i];
        /* No table for what the scan does not have. */
        s->dc[i] = mean ? dc[i] : UINT8_MAX;
        s->ac[i] = fine ? ac[i] : UINT8_MAX;
        if (mean)
            p->part[comp[i]].dc = p->scans;
        if (fine)
            p->part[comp[i]].ac[p->part[comp[i]].ac[0] != 0] = p->scans;
    }
    s->comps = (uint8_t)count;
    s->shift = p->progressive ? (uint8_t)(step & 15) : 0;
    s->first = start ? (uint8_t)start : 1;
    s->last = (uint8_t)end;
    s->restart_left = p->restart;
    uint32_t at = position(in);
    input_shared(&s->in, p->job->in, at, p->job->from + p->job->size - at);
    return covered(p, true) ? ENDED : GOES_ON;
}

static flow_t segment(photo_t *p, unsigned marker)
{
    input_t *in = &p->head;
    if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7))
        return GOES_ON;
    if (marker == 0xD9) /* The end. Without some details the picture is only softer. */
        return p->progressive && covered(p, false) ? ENDED : FAILED;
    unsigned length = word(in);
    if (length < 2 || in->failed)
        return FAILED;
    uint32_t n = length - 2;
    if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2)
        return frame(p, (uint8_t)marker, n);
    if (marker >= 0xC3 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC)
        return FAILED; /* Lossless, hierarchical or arithmetic. */
    if (marker == 0xC4)
        return tables(p, n);
    if (marker == 0xDB)
        return quant(p, n);
    if (marker == 0xDD) {
        if (n != 2)
            return FAILED;
        p->restart = (uint16_t)word(in);
        return GOES_ON;
    }
    if (marker == 0xDA)
        return scan_header(p, n);
    return input_skip(in, n) ? GOES_ON : FAILED;
}

static flow_t walk(photo_t *p)
{
    input_t *in = &p->head;
    /* By bytes, so that a picture of nothing but tables also waits for the next frame. */
    for (uint32_t stop = position(in) + WALK_PER_STEP; position(in) < stop;) {
        unsigned b = input_byte(in);
        if (in->failed)
            return p->progressive && covered(p, false) ? ENDED : FAILED;
        if (b != 0xFF)
            continue; /* Data of a scan, or padding. */
        unsigned m = input_byte(in);
        while (m == 0xFF && !in->failed)
            m = input_byte(in);
        if (p->skipping && (m == 0 || (m >= 0xD0 && m <= 0xD7)))
            continue;
        p->skipping = false;
        flow_t f = segment(p, m);
        if (f != GOES_ON)
            return f;
    }
    return GOES_ON;
}

void photo_start(photo_t *p, picture_job_t *job)
{
    memset(p, 0, sizeof *p);
    p->job = job;
    input_shared(&p->head, job->in, job->from, job->size);
}

static bool begin(photo_t *p)
{
    for (int c = 0; c < p->comps; c++) {
        if (!(p->known & 1 << p->part[c].q))
            return false;
        p->part[c].last_dc = 0;
    }
    p->job->w = p->canvas.w;
    p->job->h = p->canvas.h;
    return p->decoding = true;
}

static bool next_row(photo_t *p)
{
    for (int i = 0; i < p->scans; i++)
        if (p->scan[i].dc[0] != UINT8_MAX && !scan_row(p, &p->scan[i]))
            return false;
    for (int c = 0; p->progressive && c < p->comps; c++)
        if (!refined_row(p, c))
            return false;
    p->row++;
    for (int i = 0; i < p->scans && p->row < p->down; i++)
        if (p->scan[i].in.failed && p->scan[i].dc[0] != UINT8_MAX)
            return false; /* It ends before the picture does. */
    int done = p->canvas.h;
    for (int c = 0; c < p->comps; c++) {
        int reach = canvas_reach(&p->canvas, c, p->row * p->part[c].v * p->part[c].scale);
        if (p->row < p->down && reach < done)
            done = reach;
    }
    canvas_write(&p->canvas, done, p->job);
    return !p->canvas.failed;
}

flow_t photo_step(photo_t *p)
{
    if (!p->decoding) {
        flow_t f = walk(p);
        return f != ENDED ? f : begin(p) ? GOES_ON : FAILED;
    }
    /* Work is counted in values: 64 to read and as many as the block gets samples. */
    int per_row = 0;
    for (int c = 0; c < p->comps; c++)
        per_row += p->part[c].bw * p->part[c].v * (24 + 3 * p->part[c].scale * p->part[c].scale);
    for (int work = 0; work < WORK_PER_STEP && p->row < p->down; work += per_row)
        if (!next_row(p))
            return FAILED;
    return p->row < p->down ? GOES_ON : ENDED;
}

/* --- On its way --- */

enum { DATA, MARKER, LENGTH, INSIDE };

static void noticed(photo_watch_t *w)
{
    const uint8_t *h = w->head;
    if (w->marker >= 0xC0 && w->marker <= 0xC2) {
        w->progressive = w->marker == 0xC2 && (h[5] == 1 || h[5] == 3);
        w->comps = h[5];
        for (int c = 0; c < 3; c++)
            w->id[c] = h[6 + 3 * c];
    } else if (w->marker == 0xDA && w->progressive && h[0] <= 3) {
        const uint8_t *range = h + 1 + 2 * h[0];
        for (int i = 0; i < h[0] && !(range[2] >> 4); i++)
            for (int c = 0; c < w->comps; c++)
                if (w->id[c] == h[1 + 2 * i]) {
                    w->mean |= (uint8_t)(!range[0] << c);
                    w->detail |= (uint8_t)((range[0] == 1) << c);
                    if (!c && range[0])
                        w->light = range[0] > 1 ? 63 : range[1];
                }
        int all = (1 << w->comps) - 1;
        w->whole = w->mean == all && w->detail == all && w->light == 63;
    }
}

bool photo_watch(photo_watch_t *w, const uint8_t *data, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        uint8_t b = data[i];
        switch (w->state) {
        case DATA:
            w->state = b == 0xFF ? MARKER : DATA;
            break;
        case MARKER:
            if (b == 0xFF)
                break;
            w->state = DATA;
            if (b < 2 || (b >= 0xD0 && b <= 0xD8))
                break;
            /* The next scan starts, so the last one that matters is here to its end. */
            if (w->whole)
                return true;
            w->marker = b;
            w->state = LENGTH;
            w->at = 0;
            break;
        case LENGTH:
            w->left = (uint16_t)(w->left << 8 | b);
            if (!w->at++)
                break;
            w->at = 0;
            w->left = (uint16_t)(w->left > 2 ? w->left - 2 : 0);
            memset(w->head, 0, sizeof w->head);
            w->state = w->left ? INSIDE : DATA;
            break;
        case INSIDE:
            if (w->at < sizeof w->head)
                w->head[w->at++] = b;
            if (--w->left)
                break;
            noticed(w);
            w->state = DATA;
            break;
        }
    }
    return false;
}
