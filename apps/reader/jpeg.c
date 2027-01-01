/* JPEG covers, after ITU T.81: Huffman codes, 8-bit samples, grey or YCbCr with the chroma at
 * full, half or quarter size.
 *
 * A large picture needs only the DC value of each block, which is 8 times the mean of its 64
 * samples: that is the picture at 1/8, already averaged. A progressive file sends those values
 * first, in one scan or one scan per component, so its later scans are never read. Only a small
 * baseline picture goes through the whole inverse DCT. Every scan is read through its own input,
 * so separate scans for each component are decoded side by side, a row of blocks at a time. */
#include <string.h>

#include "reader.h"

enum { HEAD, PIXELS };
enum { WALK_PER_STEP = 16384, BLOCKS_PER_STEP = 800, FULL_BLOCKS_PER_STEP = 120 };

static const uint8_t zigzag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

/* 4096 C(u)/2 cos((2x + 1) u pi / 16), with C(0) = 1/sqrt(2) and C(u) = 1 otherwise. */
static const int16_t idct_table[8][8] = {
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

static void fill(scan_t *s)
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

static void take(scan_t *s, unsigned n)
{
    s->bits <<= n;
    s->count = (uint8_t)(s->count - n);
}

static int receive(scan_t *s, unsigned n)
{
    if (!n)
        return 0;
    fill(s);
    int v = (int)(s->bits >> (32 - n));
    take(s, n);
    /* The upper half of the range is positive, the lower half stands for negative values. */
    return v < 1 << (n - 1) ? v - (1 << n) + 1 : v;
}

static int decode(scan_t *s, const huffman_t *t)
{
    fill(s);
    unsigned f = t->fast[s->bits >> 24];
    if (f) {
        take(s, f >> 8);
        return f & 255;
    }
    unsigned code = 0, first = 0, index = 0;
    for (unsigned len = 1; len <= 16; len++) {
        code |= s->bits >> (32 - len) & 1;
        unsigned n = t->count[len];
        if (code - first < n) {
            take(s, len);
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
static void restart(jpeg_t *p, scan_t *s)
{
    if (!p->restart)
        return;
    if (!s->restart_left) {
        s->bits = 0;
        s->count = 0;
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
            p->comp[s->comp[c]].pred = 0;
        s->restart_left = p->restart;
    }
    s->restart_left--;
}

/* --- Blocks --- */

/* The DC value as a sample, and the AC values into `coef` when it is given. */
static bool block(jpeg_t *p, scan_t *s, int c, int32_t *coef, int *dc)
{
    jpeg_comp_t *k = &p->comp[s->comp[c]];
    const uint16_t *q = p->qt[k->q];
    int t = decode(s, &p->table[s->dc[c]]);
    if (t < 0 || t > 15)
        return false;
    k->pred = clamp(k->pred + receive(s, (unsigned)t), -4096, 4096);
    int32_t v = clamp(k->pred * (1 << s->al), -2048, 2048) * q[0];
    *dc = clamp((int)(v / 8) + 128, 0, 255);
    if (coef) {
        memset(coef, 0, 64 * sizeof *coef);
        coef[0] = clamp(v, -32767, 32767);
    }
    if (p->progressive)
        return true;
    const huffman_t *ac = &p->table[s->ac[c]];
    for (int i = 1; i < 64;) {
        int rs = decode(s, ac);
        if (rs < 0)
            return false;
        int r = rs >> 4, n = rs & 15;
        if (!n) {
            if (r != 15)
                break;
            i += 16;
            continue;
        }
        i += r;
        if (i > 63)
            return false;
        int value = receive(s, (unsigned)n);
        if (coef)
            coef[zigzag[i]] = clamp(value * (int32_t)q[i], -32767, 32767);
        i++;
    }
    return true;
}

static void idct(const int32_t *coef, uint8_t *out)
{
    int32_t tmp[64];
    for (int v = 0; v < 8; v++) {
        const int32_t *f = coef + v * 8;
        bool flat = !(f[1] | f[2] | f[3] | f[4] | f[5] | f[6] | f[7]);
        for (int x = 0; x < 8; x++) {
            int32_t sum = 0;
            if (flat) {
                sum = idct_table[x][0] * f[0];
            } else {
                for (int u = 0; u < 8; u++)
                    sum += idct_table[x][u] * f[u];
            }
            tmp[v * 8 + x] = clamp((sum + 2048) >> 12, -65536, 65536);
        }
    }
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            int32_t sum = 0;
            for (int v = 0; v < 8; v++)
                sum += idct_table[y][v] * tmp[v * 8 + x];
            out[y * 8 + x] = (uint8_t)clamp(((sum + 2048) >> 12) + 128, 0, 255);
        }
}

static void put(jpeg_t *p, int x, int y, int lum, int cb, int cr)
{
    if (p->comps == 1) {
        sink_add(&p->sink, x, y, lum, lum, lum);
        return;
    }
    cb -= 128;
    cr -= 128;
    int r = lum + ((91881 * cr + 32768) >> 16);
    int g = lum - ((22554 * cb + 46802 * cr + 32768) >> 16);
    int b = lum + ((116130 * cb + 32768) >> 16);
    sink_add(&p->sink, x, y, clamp(r, 0, 255), clamp(g, 0, 255), clamp(b, 0, 255));
}

/* --- A small picture: whole blocks, one unit after the other --- */

static bool unit_full(jpeg_t *p)
{
    scan_t *s = &p->scan[0];
    uint8_t px[6][64];
    int32_t coef[64];
    int n = 0, dc;
    restart(p, s);
    for (int c = 0; c < s->comps; c++) {
        const jpeg_comp_t *k = &p->comp[s->comp[c]];
        for (int i = 0; i < k->h * k->v; i++, n++) {
            if (!block(p, s, c, coef, &dc))
                return false;
            idct(coef, px[n]);
        }
    }
    int hy = p->comp[0].h, w = 8 * p->hmax, h = 8 * p->vmax;
    int x0 = p->column * w, y0 = p->row * h;
    for (int y = 0; y < h && y0 + y < p->height; y++)
        for (int x = 0; x < w && x0 + x < p->width; x++) {
            int lum = px[(y / 8) * hy + x / 8][(y % 8) * 8 + x % 8];
            int at = (y / p->vmax) * 8 + x / p->hmax, luma = hy * p->comp[0].v;
            put(p, x0 + x, y0 + y, lum, p->comps > 1 ? px[luma][at] : 0,
                p->comps > 1 ? px[luma + 1][at] : 0);
        }
    return true;
}

/* --- A large picture: the DC values of a row of blocks from every scan --- */

static bool row_dc(jpeg_t *p)
{
    int dc;
    for (int i = 0; i < p->scans; i++) {
        scan_t *s = &p->scan[i];
        if (s->comps > 1 || p->comps == 1) {
            /* Interleaved: whole units across the picture. */
            for (int mx = 0; mx < p->mcus_x; mx++) {
                restart(p, s);
                for (int c = 0; c < s->comps; c++) {
                    const jpeg_comp_t *k = &p->comp[s->comp[c]];
                    int h = s->comps > 1 ? k->h : 1, v = s->comps > 1 ? k->v : 1;
                    for (int by = 0; by < v; by++)
                        for (int bx = 0; bx < h; bx++) {
                            if (!block(p, s, c, NULL, &dc))
                                return false;
                            p->dc[s->comp[c]][by][mx * h + bx] = (uint8_t)dc;
                        }
                }
            }
        } else {
            /* A component alone: its own rows of blocks. */
            const jpeg_comp_t *k = &p->comp[s->comp[0]];
            for (int by = 0; by < k->v; by++) {
                if (p->row * k->v + by >= k->bh)
                    continue;
                for (int bx = 0; bx < k->bw; bx++) {
                    restart(p, s);
                    if (!block(p, s, 0, NULL, &dc))
                        return false;
                    p->dc[s->comp[0]][by][bx] = (uint8_t)dc;
                }
            }
        }
    }
    int across = (p->width + 7) / 8, down = (p->height + 7) / 8;
    for (int i = 0; i < p->vmax; i++) {
        int y = p->row * p->vmax + i;
        if (y >= down)
            break;
        for (int x = 0; x < across; x++) {
            int v[3] = {0, 128, 128};
            for (int c = 0; c < p->comps; c++) {
                const jpeg_comp_t *k = &p->comp[c];
                v[c] = p->dc[c][i * k->v / p->vmax][x * k->h / p->hmax];
            }
            put(p, x, y, v[0], v[1], v[2]);
        }
    }
    return true;
}

/* --- Markers --- */

static unsigned word(input_t *in)
{
    unsigned hi = input_byte(in);
    return hi << 8 | input_byte(in);
}

static flow_t frame(jpeg_t *p, uint8_t marker, uint32_t n)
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
    for (int c = 0; c < p->comps; c++) {
        jpeg_comp_t *k = &p->comp[c];
        k->id = input_byte(in);
        unsigned hv = input_byte(in);
        k->q = input_byte(in);
        k->h = (uint8_t)(hv >> 4);
        k->v = (uint8_t)(hv & 15);
        if (p->comps == 1)
            k->h = k->v = 1;
        if (k->q > 3 || k->h < 1 || k->h > 2 || k->v < 1 || k->v > 2 ||
            (c && (k->h != 1 || k->v != 1)))
            return FAILED;
    }
    p->hmax = p->comp[0].h;
    p->vmax = p->comp[0].v;
    p->mcus_x = (uint16_t)((p->width + 8 * p->hmax - 1) / (8 * p->hmax));
    p->mcus_y = (uint16_t)((p->height + 8 * p->vmax - 1) / (8 * p->vmax));
    for (int c = 0; c < p->comps; c++) {
        jpeg_comp_t *k = &p->comp[c];
        k->bw = (uint16_t)(((p->width * k->h + p->hmax - 1) / p->hmax + 7) / 8);
        k->bh = (uint16_t)(((p->height * k->v + p->vmax - 1) / p->vmax + 7) / 8);
    }
    return in->failed ? FAILED : GOES_ON;
}

static bool in_use(const jpeg_t *p, int slot)
{
    for (int i = 0; i < p->scans; i++)
        for (int c = 0; c < p->scan[i].comps; c++)
            if (p->scan[i].dc[c] == slot || (!p->progressive && p->scan[i].ac[c] == slot))
                return true;
    return false;
}

static flow_t tables(jpeg_t *p, uint32_t n)
{
    input_t *in = &p->head;
    while (n) {
        if (n < 17)
            return FAILED;
        unsigned which = input_byte(in), kind = which >> 4, number = which & 15;
        if (kind > 1 || number > 3)
            return FAILED;
        int slot = p->current[kind][number] - 1;
        if (slot < 0 || in_use(p, slot)) {
            if (p->tables == JPEG_TABLES)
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
        p->current[kind][number] = (uint8_t)(slot + 1);
        n -= 17 + total;
    }
    return in->failed ? FAILED : GOES_ON;
}

static flow_t quant(jpeg_t *p, uint32_t n)
{
    input_t *in = &p->head;
    while (n) {
        unsigned which = input_byte(in), wide = which >> 4, number = which & 15;
        unsigned size = 1 + 64 * (wide + 1);
        if (wide > 1 || number > 3 || n < size)
            return FAILED;
        for (int i = 0; i < 64; i++)
            p->qt[number][i] = (uint16_t)(wide ? word(in) : input_byte(in));
        p->qt_set |= (uint8_t)(1 << number);
        n -= size;
    }
    return in->failed ? FAILED : GOES_ON;
}

static flow_t scan_header(jpeg_t *p, uint32_t n)
{
    input_t *in = &p->head;
    unsigned count = input_byte(in);
    if (!p->width || count < 1 || count > 3 || n != 4 + 2 * count)
        return FAILED;
    scan_t s;
    s.comps = (uint8_t)count;
    uint8_t mine = 0;
    for (unsigned i = 0; i < count; i++) {
        unsigned id = input_byte(in), which = input_byte(in), c = 0;
        while (c < p->comps && p->comp[c].id != id)
            c++;
        if (c == p->comps || mine & 1 << c || which >> 4 > 3 || (which & 15) > 3)
            return FAILED;
        mine |= (uint8_t)(1 << c);
        s.comp[i] = (uint8_t)c;
        s.dc[i] = (uint8_t)(p->current[0][which >> 4] - 1);
        s.ac[i] = (uint8_t)(p->current[1][which & 15] - 1);
    }
    unsigned start = input_byte(in), end = input_byte(in), approx = input_byte(in);
    if (in->failed)
        return FAILED;
    bool first_dc = start == 0 && approx >> 4 == 0;
    if (!p->progressive && (start != 0 || end != 63))
        return FAILED;
    p->skipping = true;
    if (!first_dc || mine & p->covered)
        return GOES_ON; /* A later scan, which a cover does without. */
    if (p->scans == 3 || (approx & 15) > 13)
        return FAILED;
    for (unsigned i = 0; i < count; i++)
        if (s.dc[i] >= JPEG_TABLES || (!p->progressive && s.ac[i] >= JPEG_TABLES))
            return FAILED;
    s.al = p->progressive ? (uint8_t)(approx & 15) : 0;
    s.bits = 0;
    s.count = 0;
    s.marker = false;
    s.seen = 0;
    s.restart_left = p->restart;
    uint32_t at = position(in);
    input_shared(&s.in, p->file, at, p->size - at);
    p->scan[p->scans++] = s;
    p->covered |= mine;
    return p->covered == (1 << p->comps) - 1 ? ENDED : GOES_ON;
}

static flow_t segment(jpeg_t *p, unsigned marker)
{
    input_t *in = &p->head;
    if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7))
        return GOES_ON;
    if (marker == 0xD9)
        return FAILED; /* The end, before the pixels were all there. */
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

static flow_t walk(jpeg_t *p)
{
    input_t *in = &p->head;
    /* By bytes, so that a picture of nothing but tables also waits for the next frame. */
    for (uint32_t stop = position(in) + WALK_PER_STEP; position(in) < stop;) {
        unsigned b = input_byte(in);
        if (in->failed)
            return FAILED;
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

static bool ready(jpeg_t *p)
{
    for (int c = 0; c < p->comps; c++)
        if (!(p->qt_set & 1 << p->comp[c].q))
            return false;
    os_file_t *out = p->sink.out;
    int across = (p->width + 7) / 8, down = (p->height + 7) / 8;
    bool enough = !PICTURE_WHOLE || across >= COVER_W || down >= COVER_H;
    p->dc_only = enough && sink_start(&p->sink, p->sum_, p->hits_, SINK_ROWS, across, down,
                                      COVER_W, COVER_H, out);
    if (!p->dc_only) {
        /* Too small for 1/8: every sample, which needs one scan with all of the components. */
        if (p->progressive || p->scans != 1 || p->scan[0].comps != p->comps ||
            !sink_start(&p->sink, p->sum_, p->hits_, SINK_ROWS, p->width, p->height, COVER_W,
                        COVER_H, out)) {
            /* A small picture is better than none. */
            p->dc_only = PICTURE_WHOLE && sink_start(&p->sink, p->sum_, p->hits_, SINK_ROWS, across,
                                                     down, COVER_W, COVER_H, out);
            if (!p->dc_only)
                return false;
        } else if (p->comps == 1)
            p->mcus_x = p->comp[0].bw, p->mcus_y = p->comp[0].bh;
    }
    for (int c = 0; c < p->comps; c++)
        p->comp[c].pred = 0;
    p->row = p->column = 0;
    p->phase = PIXELS;
    return true;
}

void jpeg_start(jpeg_t *p, os_file_t *file, uint32_t size, os_file_t *out)
{
    memset(p, 0, offsetof(jpeg_t, qt));
    p->file = file;
    p->size = size;
    p->sink.out = out;
    p->phase = HEAD;
    input_shared(&p->head, file, 0, size);
}

static bool ended_early(const jpeg_t *p)
{
    for (int i = 0; i < p->scans; i++)
        if (p->scan[i].in.failed)
            return true;
    return false;
}

flow_t jpeg_step(jpeg_t *p)
{
    if (p->phase == HEAD) {
        if (!p->width && position(&p->head) == 0 &&
            (input_byte(&p->head) != 0xFF || input_byte(&p->head) != 0xD8))
            return FAILED;
        flow_t f = walk(p);
        if (f != ENDED)
            return f;
        return ready(p) ? GOES_ON : FAILED;
    }
    int budget = p->dc_only ? BLOCKS_PER_STEP : FULL_BLOCKS_PER_STEP;
    int per_row = p->mcus_x * (p->comp[0].h * p->comp[0].v + p->comps - 1);
    while (budget > 0 && p->row < p->mcus_y) {
        if (p->dc_only) {
            if (!row_dc(p))
                return FAILED;
            budget -= per_row;
            p->row++;
        } else {
            if (!unit_full(p))
                return FAILED;
            budget -= p->comp[0].h * p->comp[0].v + p->comps - 1;
            if (++p->column < p->mcus_x)
                continue;
            p->column = 0;
            p->row++;
        }
        if (p->row < p->mcus_y && ended_early(p))
            return FAILED;
        sink_rows_done(&p->sink, p->dc_only ? p->row * p->vmax : p->row * 8 * p->vmax);
        if (p->sink.failed)
            return FAILED;
    }
    if (p->row < p->mcus_y)
        return GOES_ON;
    return sink_end(&p->sink) ? ENDED : FAILED;
}
