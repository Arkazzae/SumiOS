/* JPEG, ITU T.81: baseline and extended with Huffman codes, and progressive, 8 bits, up to three
 * components.
 *
 * A picture is decoded at 1/1, 1/2, 1/4 or 1/8, the smallest size that still has a pixel for every
 * one on the screen, and only for the columns that show.
 *
 * With one scan, blocks are turned into pixels as they come. Every so often the place in the file
 * is remembered, so that another part of the picture does not start from its top.
 *
 * With several scans the file is first searched for them. All are then read next to each other,
 * one row of units from each at a time, so only that row's coefficients are in memory. */
#include "jpeg.h"

enum {
    SCANS = 24,
    MARKS = 48,
    BUFFER = 512, /* Of each scan when there are several, */
    ONLY_BUFFER = 4096, /* or of the only one. */
    LEAST_BUFFER = 64,
    THUMB_FROM = 1000000, /* Pixels of a picture whose thumbnail is shown first. */
    NOWHERE = 255,
};

enum { THUMB, REOPEN, PLAN, SURVEY, PAINT, WHOLE_PAINT };

/* What reading a segment led to. */
typedef enum { WENT_ON, AT_SCAN, AT_END, BROKEN, STRANGE, NO_ROOM } found_t;

typedef struct {
    uint8_t id, h, v, table;
    uint32_t across, down; /* Blocks without the ones that only fill a unit. */
    /* In the row of units that is being read: */
    uint32_t from, count; /* Blocks that show, of each row, */
    uint32_t columns;     /* and all of them. */
    uint8_t *cells;       /* Pixels, or coefficients that become pixels. */
    uint32_t *known;      /* 64 bits for each block: these coefficients are not zero. */
} part_t;

typedef struct {
    uint32_t at; /* Of its data in the file. */
    uint32_t interval;
    const uint8_t *dc[3], *ac[3];
    uint8_t first, last, high, low;
    uint8_t parts, part[3];
    bool used, dead;
    /* While it is read: */
    bits_t bits;
    int16_t before[3];
    uint32_t blank, todo; /* Blocks without anything to come, units until a restart. */
} scan_t;

typedef struct {
    uint32_t at, bits, todo;
    int32_t left, made_up;
    int16_t before[3];
    uint8_t marker;
    bool stopped;
} mark_t;

typedef struct {
    uint32_t base, end, at;
    uint32_t w, h, units, unit_rows;
    uint32_t interval;
    uint32_t thumb_at, thumb_size;
    uint32_t kept; /* Of the memory, for all views. 0: the header has to be read again. */
    part_t part[3];
    uint8_t parts, h_most, v_most;
    bool progressive, rgb, exif, straight, surveyed, damaged, thumb_shown;
    uint8_t have; /* Bits of the quantization tables that came. */
    uint16_t quant[4][64];
    /* Of each component, as it was at its first scan. The next scan may come with another table. */
    uint16_t own[3][64];
    uint8_t owned; /* Bits of the components that have theirs. */
    const uint8_t *table[2][4];
    scan_t *scan[SCANS];
    uint8_t scans;
    pieces_t search;
    uint32_t segments; /* Read since the end of a scan, 0 while that is looked for. */
    mark_t *marks;
    uint32_t marks_every, marks_have;

    /* The view. */
    uint8_t stage, side;
    uint8_t next_scan;
    bool preview;
    uint32_t unit0, unit1, row0, row1; /* Units that show. */
    uint32_t row, unit;
    uint32_t line; /* Of blocks, where a scan has only one component. */
    bool reading;  /* In the middle of a scan's part of the row. */
    uint32_t y0, y1;
    codes_t *codes; /* First the DC tables of a scan's parts, then the AC tables. */
    uint8_t place[64];
} jpeg_t;

static const uint8_t zigzag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

/* --- Segments --- */

static found_t quantization(picture_t *p, jpeg_t *j, uint32_t at, uint32_t size)
{
    uint8_t b[64];
    if (size > 2 * 4 * 129) /* There are only four tables. */
        return BROKEN;
    while (size) {
        if (!picture_read_at(p, at, b, 1))
            return BROKEN;
        int id = b[0] & 15, wide = b[0] >> 4;
        uint32_t need = 1 + (wide ? 128 : 64);
        if (id > 3 || wide > 1 || size < need)
            return BROKEN;
        for (int half = 0; half <= wide; half++) {
            if (!picture_read_at(p, at + 1 + 64 * (uint32_t)half, b, 64))
                return BROKEN;
            for (int i = 0; i < 64 >> wide; i++)
                j->quant[id][32 * half + i] = (uint16_t)(wide ? big16(b + 2 * i) : b[i]);
        }
        j->have |= (uint8_t)(1 << id);
        at += need;
        size -= need;
    }
    return WENT_ON;
}

static found_t huffman(picture_t *p, jpeg_t *j, uint32_t at, uint32_t size)
{
    uint8_t head[17];
    if (size > 8 * (17 + 256)) /* And eight of these. */
        return BROKEN;
    while (size) {
        int n;
        if (size < 17 || !picture_read_at(p, at, head, 17))
            return BROKEN;
        if ((head[0] & ~0x13) || !picture_codes_valid(head + 1, &n) || size < 17 + (uint32_t)n)
            return BROKEN;
        uint8_t *raw = picture_take(p, 16 + (size_t)n);
        if (!raw)
            return NO_ROOM;
        memcpy(raw, head + 1, 16);
        if (!picture_read_at(p, at + 17, raw + 16, (size_t)n))
            return BROKEN;
        j->table[head[0] >> 4][head[0] & 3] = raw;
        at += 17 + (uint32_t)n;
        size -= 17 + (uint32_t)n;
    }
    return WENT_ON;
}

static found_t frame(picture_t *p, jpeg_t *j, uint32_t at, uint32_t size)
{
    uint8_t b[6 + 9];
    if (size < 6 || !picture_read_at(p, at, b, 6))
        return BROKEN;
    if (b[0] != 8 || (b[5] != 1 && b[5] != 3))
        return STRANGE;
    if (size != 6 + 3u * b[5] || !picture_read_at(p, at + 6, b + 6, 3u * b[5]))
        return BROKEN;
    j->h = big16(b + 1);
    j->w = big16(b + 3);
    if (!j->w || !j->h)
        return BROKEN;
    j->h_most = j->v_most = 1;
    for (int i = 0; i < b[5]; i++) {
        part_t *c = &j->part[i];
        *c = (part_t){.id = b[6 + 3 * i], .h = b[7 + 3 * i] >> 4, .v = b[7 + 3 * i] & 15,
                      .table = b[8 + 3 * i]};
        if (!c->h || c->h > 4 || !c->v || c->v > 4 || c->table > 3)
            return BROKEN;
        if (b[5] == 1)
            c->h = c->v = 1; /* One component is never interleaved. */
        j->h_most = c->h > j->h_most ? c->h : j->h_most;
        j->v_most = c->v > j->v_most ? c->v : j->v_most;
    }
    int blocks = 0;
    for (int i = 0; i < b[5]; i++) {
        part_t *c = &j->part[i];
        if (j->h_most % c->h || j->v_most % c->v)
            return STRANGE;
        c->across = ((j->w * c->h + j->h_most - 1) / j->h_most + 7) / 8;
        c->down = ((j->h * c->v + j->v_most - 1) / j->v_most + 7) / 8;
        blocks += c->h * c->v;
    }
    if (blocks > 10)
        return BROKEN;
    j->units = (j->w + 8u * j->h_most - 1) / (8u * j->h_most);
    j->unit_rows = (j->h + 8u * j->v_most - 1) / (8u * j->v_most);
    if (b[5] == 3 && j->part[0].id == 'R' && j->part[1].id == 'G' && j->part[2].id == 'B')
        j->rgb = true;
    j->parts = b[5];
    return WENT_ON;
}

static found_t scan(picture_t *p, jpeg_t *j, uint32_t at, uint32_t size)
{
    uint8_t b[10];
    if (!j->parts || size < 6 || size > sizeof b || !picture_read_at(p, at, b, size))
        return BROKEN;
    int n = b[0];
    if (n < 1 || n > j->parts || size != 4 + 2u * (uint32_t)n)
        return BROKEN;
    if (j->scans == SCANS)
        return NO_ROOM;
    scan_t *s = picture_take(p, sizeof *s);
    if (!s)
        return NO_ROOM;
    memset(s, 0, sizeof *s);
    s->first = b[size - 3];
    s->last = b[size - 2];
    s->high = b[size - 1] >> 4;
    s->low = b[size - 1] & 15;
    s->interval = j->interval;
    s->at = at + size;
    s->parts = (uint8_t)n;
    if (!j->progressive) {
        s->first = s->high = s->low = 0;
        s->last = 63;
    } else if (s->last > 63 || s->first > s->last || (s->first ? n != 1 : s->last != 0) ||
               s->low > 13 || s->high > 13) {
        return BROKEN;
    }
    for (int i = 0; i < n; i++) {
        int k = 0, tables = b[2 + 2 * i];
        while (k < j->parts && j->part[k].id != b[1 + 2 * i])
            k++;
        if (k == j->parts || (tables & 0xCC) || (i && k <= s->part[i - 1]) ||
            !(j->have >> j->part[k].table & 1))
            return BROKEN;
        s->part[i] = (uint8_t)k;
        if (!(j->owned >> k & 1))
            memcpy(j->own[k], j->quant[j->part[k].table], sizeof j->own[k]);
        j->owned |= (uint8_t)(1 << k);
        s->dc[i] = j->table[0][tables >> 4];
        s->ac[i] = j->table[1][tables & 3];
        if ((!s->first && !s->high && !s->dc[i]) || (s->last && !s->ac[i]))
            return BROKEN;
    }
    j->scan[j->scans++] = s;
    return AT_SCAN;
}

/* The orientation, and where the thumbnail is. Anything odd in here is left out. */
static void exif(picture_t *p, jpeg_t *j, uint32_t at, uint32_t size)
{
    uint8_t b[12];
    if (j->exif || size < 14 || !picture_read_at(p, at, b, 6) || memcmp(b, "Exif\0", 6))
        return;
    uint32_t tiff = at + 6, room = size - 6;
    if (!picture_read_at(p, tiff, b, 8) || (memcmp(b, "II*", 4) && memcmp(b, "MM\0*", 4)))
        return;
    bool big = b[0] == 'M';
    uint32_t folder = big ? big32(b + 4) : little32(b + 4), found = 0, length = 0;
    j->exif = true;
    for (int k = 0; k < 2 && folder && folder < room && room - folder >= 2; k++) {
        if (!picture_read_at(p, tiff + folder, b, 2))
            return;
        uint32_t n = big ? big16(b) : little16(b);
        folder += 2;
        for (; n && room - folder >= 12; n--, folder += 12) {
            if (!picture_read_at(p, tiff + folder, b, 12))
                return;
            uint32_t tag = big ? big16(b) : little16(b);
            uint32_t is_short = big ? big16(b + 8) : little16(b + 8);
            uint32_t is_long = big ? big32(b + 8) : little32(b + 8);
            if (!k && tag == 0x112 && is_short >= 1 && is_short <= 8)
                p->turn = (uint8_t)is_short;
            if (k && tag == 0x201)
                found = is_long;
            if (k && tag == 0x202)
                length = is_long;
        }
        if (n || room - folder < 4 || !picture_read_at(p, tiff + folder, b, 4))
            break;
        folder = big ? big32(b) : little32(b);
    }
    if (found && found < room && length > 100 && length <= room - found) {
        j->thumb_at = tiff + found;
        j->thumb_size = length;
    }
}

/* Reads the segment at j->at and goes behind it. */
static found_t segment(picture_t *p, jpeg_t *j)
{
    uint8_t b[14];
    if (j->at >= j->end || j->end - j->at < 2 || !picture_read_at(p, j->at, b, 2) || b[0] != 0xFF)
        return BROKEN;
    int marker = b[1];
    if (marker == 0xFF) {
        j->at++;
        p->work--;
        return WENT_ON;
    }
    j->at += 2;
    if (marker == 0xD9)
        return AT_END;
    if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8))
        return WENT_ON;
    if (j->end - j->at < 2 || !picture_read_at(p, j->at, b, 2))
        return BROKEN;
    uint32_t size = big16(b), at = j->at + 2;
    if (size < 2 || size > j->end - j->at)
        return BROKEN;
    j->at += size;
    size -= 2;
    p->work -= 20;
    switch (marker) {
    case 0xDB:
        return quantization(p, j, at, size);
    case 0xC4:
        return huffman(p, j, at, size);
    case 0xC0:
    case 0xC1:
    case 0xC2:
        if (j->parts)
            return BROKEN; /* A second frame. */
        j->progressive = marker == 0xC2;
        return frame(p, j, at, size);
    case 0xC3: /* Lossless, differential or arithmetic. */
    case 0xC5:
    case 0xC6:
    case 0xC7:
    case 0xC9:
    case 0xCA:
    case 0xCB:
    case 0xCD:
    case 0xCE:
    case 0xCF:
        return STRANGE;
    case 0xDD:
        if (size != 2 || !picture_read_at(p, at, b, 2))
            return BROKEN;
        j->interval = big16(b);
        return WENT_ON;
    case 0xDA:
        return scan(p, j, at, size);
    case 0xE1:
        if (!j->base && !j->scans) /* Behind a scan it is too late to turn the picture. */
            exif(p, j, at, size);
        return p->lost ? BROKEN : WENT_ON;
    case 0xEE:
        if (size >= 12 && picture_read_at(p, at, b, 12) && !memcmp(b, "Adobe", 5) && !b[11])
            j->rgb = true;
        return p->lost ? BROKEN : WENT_ON;
    default:
        return WENT_ON;
    }
}

/* Everything up to the first scan of the picture that starts at `base`. */
static picture_result_t header(picture_t *p, uint32_t base, uint32_t end)
{
    jpeg_t *j = p->state;
    jpeg_t old = {0};
    found_t r;
    p->used = (uint32_t)((sizeof *j + 7) & ~(size_t)7);
    /* Only what belongs to the file stays. */
    old.exif = j->exif;
    old.thumb_at = j->thumb_at;
    old.thumb_size = j->thumb_size;
    old.thumb_shown = j->thumb_shown;
    *j = old;
    j->base = base;
    j->end = end;
    j->at = base + 2;
    for (int i = 0; (r = segment(p, j)) == WENT_ON; i++)
        if (i > 2000)
            return PICTURE_DAMAGED;
    if (r != AT_SCAN)
        return r == STRANGE ? PICTURE_FOREIGN : r == NO_ROOM ? PICTURE_LARGE : PICTURE_DAMAGED;
    j->at = j->scan[0]->at;
    j->straight = !j->progressive && j->scan[0]->parts == j->parts;
    if (j->straight) {
        j->marks_every = j->unit_rows / MARKS + 1;
        j->marks = picture_take(p, MARKS * sizeof *j->marks);
        if (!j->marks)
            return PICTURE_LARGE;
    } else {
        j->search = (pieces_t){.data = picture_take(p, BUFFER), .size = BUFFER, .end = end};
        if (!j->search.data)
            return PICTURE_LARGE;
        pieces_seek(&j->search, j->at);
    }
    j->kept = p->used;
    return PICTURE_MORE;
}

picture_result_t picture_jpeg_open(picture_t *p)
{
    p->state = picture_take(p, sizeof(jpeg_t));
    if (!p->state)
        return PICTURE_LARGE;
    memset(p->state, 0, sizeof(jpeg_t));
    picture_result_t r = header(p, 0, p->source.size);
    const jpeg_t *j = p->state;
    p->width = j->w;
    p->height = j->h;
    return r;
}

void picture_jpeg_view(picture_t *p)
{
    jpeg_t *j = p->state;
    const picture_view_t *v = &p->view;
    bool all = v->w == v->width && v->h == v->height;
    if (j->base || !j->kept) /* The last view ended in the thumbnail, or the card failed. */
        j->stage = REOPEN;
    else if (j->straight && all && j->thumb_at && !j->thumb_shown &&
             (uint64_t)j->w * j->h > THUMB_FROM)
        j->stage = THUMB;
    else
        j->stage = PLAN;
    j->thumb_shown = true;
}

/* --- Blocks --- */

static bool block_dc(picture_t *p, scan_t *s, bits_t *b, const codes_t *t, int i)
{
    int n = symbol(p, b, t);
    if (n < 0 || n > 15)
        return false;
    if (n)
        s->before[i] = (int16_t)(s->before[i] + signed_bits(p, b, n));
    return true;
}

static int16_t scaled(int32_t value, uint32_t quant)
{
    int32_t v = (int32_t)((uint32_t)value * quant);
    return (int16_t)(v < -16383 ? -16383 : v > 16383 ? 16383 : v);
}

/* Goes past the values from k to the end of a block. Most of a large picture that is shown small is
 * read here, so the bits stay in registers. */
static bool pass_over(picture_t *p, bits_t *b, const codes_t *t, int k)
{
    uint32_t bits = b->bits;
    int32_t left = b->left;
    while (k < 64) {
        if (left < 23) { /* A short code and the longest value. */
            b->bits = bits;
            b->left = left;
            picture_bits_fill(p, b);
            bits = b->bits;
            left = b->left;
        }
        int rs = t->fast[bits >> 24], n = rs >> 8;
        if (rs) {
            rs &= 255;
        } else {
            b->bits = bits;
            b->left = left;
            rs = picture_codes_long(b, t->raw);
            if (rs < 0)
                return false;
            bits_need(p, b);
            bits = b->bits;
            left = b->left;
        }
        n += rs & 15;
        bits <<= n;
        left -= n;
        if (rs & 15)
            k += (rs >> 4) + 1;
        else if (rs == 0xF0)
            k += 16;
        else if (rs)
            return false;
        else
            break;
        if (k > 64 && rs != 0xF0)
            return false;
    }
    b->bits = bits;
    b->left = left;
    return true;
}

/* A whole block with its side x side low coefficients, and whether there is more than the first.
 * NULL for `c` only reads past it. -1 for a mistake in the data. */
static int block(picture_t *p, jpeg_t *j, scan_t *s, int i, int16_t *c, const uint16_t *quant)
{
    bits_t *b = &s->bits;
    const codes_t *ac = &j->codes[s->parts + i];
    int more = 0, reach = !c || j->side == 1 ? 0 : j->side == 2 ? 4 : j->side == 4 ? 24 : 63;
    if (!block_dc(p, s, b, &j->codes[i], i))
        return -1;
    if (c) {
        memset(c, 0, (size_t)(j->side * j->side) * sizeof *c);
        c[0] = scaled(s->before[i], quant ? quant[0] : 1);
    }
    for (int k = 1; k < 64; k++) {
        if (k > reach) {
            if (!pass_over(p, b, ac, k))
                return -1;
            break;
        }
        int rs = symbol(p, b, ac), n = rs & 15;
        if (rs < 0)
            return -1;
        if (!n) {
            if (rs != 0xF0) {
                if (rs)
                    return -1;
                break;
            }
            k += 15;
            continue;
        }
        k += rs >> 4;
        if (k > 63)
            return -1;
        if (c && j->place[k] != NOWHERE) {
            c[j->place[k]] = scaled(signed_bits(p, b, n), quant ? quant[k] : 1);
            more = 1;
        } else {
            bits_need(p, b);
            bits_drop(b, n);
        }
    }
    return bits_over(b) ? -1 : more;
}

static inline bool known(const uint32_t *bits, int k)
{
    return bits[k >> 5] >> (k & 31) & 1;
}

static inline void correct(int16_t *c, int bit)
{
    if (!(*c & bit))
        *c = (int16_t)(*c + (*c < 0 ? -bit : bit));
}

/* The four kinds of a progressive scan. `c` is NULL outside the view, `nonzero` never. */
static bool block_part(picture_t *p, jpeg_t *j, scan_t *s, int i, int16_t *c, uint32_t *nonzero)
{
    bits_t *b = &s->bits;
    int bit = 1 << s->low;
    if (!s->first) {
        if (!s->high) {
            if (!block_dc(p, s, b, &j->codes[i], i))
                return false;
            if (c)
                c[0] = (int16_t)((uint32_t)s->before[i] << s->low);
        } else {
            bits_need(p, b);
            if (bits_get(b, 1) && c)
                c[0] |= (int16_t)bit;
        }
        return !bits_over(b);
    }
    const codes_t *ac = &j->codes[s->parts + i];
    if (!s->high) {
        if (s->blank) {
            s->blank--;
            return true;
        }
        for (int k = s->first; k <= s->last; k++) {
            int rs = symbol(p, b, ac), r = rs >> 4, n = rs & 15;
            if (rs < 0)
                return false;
            if (!n && r < 15) {
                bits_need(p, b);
                s->blank = (1u << r) - 1 + (r ? bits_get(b, r) : 0);
                break;
            }
            k += r;
            if (!n)
                continue;
            if (k > s->last)
                return false;
            int32_t v = signed_bits(p, b, n);
            nonzero[k >> 5] |= 1u << (k & 31);
            if (c && j->place[k] != NOWHERE)
                c[j->place[k]] = (int16_t)((uint32_t)v << s->low);
        }
        return !bits_over(b);
    }
    int k = s->first;
    while (!s->blank && k <= s->last) {
        int rs = symbol(p, b, ac), r = rs >> 4, n = rs & 15, value = 0;
        if (rs < 0 || n > 1)
            return false;
        bits_need(p, b);
        if (n) {
            value = bits_get(b, 1) ? bit : -bit;
        } else if (r < 15) {
            s->blank = (1u << r) + (r ? bits_get(b, r) : 0);
            break;
        }
        for (; k <= s->last; k++) {
            if (known(nonzero, k)) {
                bits_need(p, b);
                if (bits_get(b, 1) && c && j->place[k] != NOWHERE)
                    correct(&c[j->place[k]], bit);
            } else if (!r--) {
                break;
            }
        }
        if (value && k <= s->last) {
            nonzero[k >> 5] |= 1u << (k & 31);
            if (c && j->place[k] != NOWHERE)
                c[j->place[k]] = (int16_t)value;
        }
        k++;
    }
    if (s->blank) {
        for (; k <= s->last; k++)
            if (known(nonzero, k)) {
                bits_need(p, b);
                if (bits_get(b, 1) && c && j->place[k] != NOWHERE)
                    correct(&c[j->place[k]], bit);
            }
        s->blank--;
    }
    return !bits_over(b);
}

/* Before each unit. Goes on behind the restart marker when an interval is over. */
static bool unit_begins(picture_t *p, scan_t *s)
{
    if (!s->interval || s->todo--)
        return true;
    bits_t *b = &s->bits;
    s->todo = s->interval - 1;
    for (int i = 0; !b->stopped; i++) {
        if (i > 64)
            return false;
        b->bits = 0;
        b->left = 0;
        picture_bits_fill(p, b);
    }
    if (b->marker < 0xD0 || b->marker > 0xD7)
        return false;
    b->bits = 0;
    b->left = b->made_up = 0;
    b->marker = 0;
    b->stopped = false;
    s->blank = 0;
    memset(s->before, 0, sizeof s->before);
    return true;
}

/* --- A view --- */

static void set_codes(jpeg_t *j, const scan_t *s)
{
    for (int i = 0; i < s->parts; i++) {
        if (!s->first && !s->high)
            picture_codes_make(&j->codes[i], s->dc[i]);
        if (s->last)
            picture_codes_make(&j->codes[s->parts + i], s->ac[i]);
    }
}

static void scan_start(scan_t *s, uint8_t *buffer, uint32_t size, uint32_t end)
{
    s->bits.in = (pieces_t){.data = buffer, .size = (uint16_t)size, .end = end};
    picture_bits_start(&s->bits, s->at);
    memset(s->before, 0, sizeof s->before);
    s->blank = 0;
    s->todo = s->interval;
    s->dead = false;
}

/* The scans that a view with this side needs. A later one that corrects a range needs all earlier
 * ones of that range. */
static void choose_scans(jpeg_t *j)
{
    int most = j->side == 8 ? 63 : j->side == 4 ? 24 : j->side == 2 ? 4 : 0;
    for (int i = j->scans - 1; i >= 0; i--) {
        scan_t *s = j->scan[i];
        s->used = s->first <= most;
        if (s->used && s->first && s->last > most)
            most = s->last;
    }
}

/* Memory for a row of units at j->side. */
static bool rows_fit(picture_t *p, jpeg_t *j)
{
    uint32_t cell = (uint32_t)(j->side * j->side) * (j->straight ? 1 : 2);
    bool history = j->progressive && j->side > 1;
    p->used = j->kept;
    choose_scans(j);
    j->codes = picture_take(p, 2u * j->parts * sizeof *j->codes);
    if (!j->codes)
        return false;
    for (int i = 0; i < j->parts; i++) {
        part_t *c = &j->part[i];
        c->from = j->unit0 * c->h;
        c->count = (j->unit1 - j->unit0) * c->h;
        c->columns = j->units * c->h;
        c->cells = picture_take(p, (size_t)c->count * c->v * cell);
        c->known = history ? picture_take(p, (size_t)c->columns * c->v * 8) : NULL;
        if (!c->cells || (history && !c->known))
            return false;
    }
    if (!history) { /* Nobody looks at them, but the scans of a preview write there. */
        uint32_t *none = picture_take(p, 8);
        if (!none)
            return false;
        for (int i = 0; i < j->parts; i++)
            j->part[i].known = none;
    }
    uint32_t before = p->used;
    for (uint32_t size = j->straight ? ONLY_BUFFER : BUFFER; size >= LEAST_BUFFER; size /= 2) {
        bool fits = true;
        p->used = before;
        for (int i = 0; i < j->scans && fits; i++)
            if (j->scan[i]->used) {
                uint8_t *buffer = picture_take(p, size);
                fits = buffer;
                if (fits)
                    scan_start(j->scan[i], buffer, size, j->end);
            }
        if (fits)
            return true;
    }
    return false;
}

/* Whether the first scan of every component has values that are nearly exact. Bits that come later are
 * missing in it, and with coarse tables that gives other colours: 40 are 5 of 255 levels. */
static bool first_scans_do(const jpeg_t *j)
{
    enum { COARSE = 40 };
    int seen = 0;
    for (int i = 0; i < j->scans; i++)
        for (int k = 0; k < j->scan[i]->parts && !j->scan[i]->first && !j->scan[i]->high; k++) {
            int part = j->scan[i]->part[k];
            if (!(seen >> part & 1) && (uint32_t)j->own[part][0] << j->scan[i]->low > COARSE)
                return false;
            seen |= 1 << part;
        }
    return true;
}

static bool plan(picture_t *p, jpeg_t *j)
{
    sink_t *s = &p->sink;
    bool painted = s->painted, clear = s->clear;
    uint32_t x0, x1, wide = 8u * j->h_most, high = 8u * j->v_most;
    picture_sink_start(s, &p->view, j->w, j->h, p->turn);
    s->painted = painted;
    s->clear = clear && !painted;
    s->grey = j->parts == 1;
    s->ycc = !j->rgb;
    picture_sink_needs(s, &x0, &x1, &j->y0, &j->y1);
    j->unit0 = x0 / wide;
    j->unit1 = (x1 + wide - 1) / wide;
    j->row0 = j->y0 / high;
    j->row1 = (j->y1 + high - 1) / high;
    j->row = j->unit = j->line = 0;
    j->next_scan = 0;
    j->reading = false;

    /* A size that is a little too small is still fine. */
    j->side = 1;
    while (j->side < 8 && (uint64_t)j->w * j->side * 20 < (uint64_t)s->to_w * 8 * 19)
        j->side *= 2;
    bool small = j->side == 1;
    if (j->preview)
        j->side = 1;
    while (!rows_fit(p, j)) {
        if (j->side == 1)
            return false;
        j->side /= 2;
    }
    if (small && first_scans_do(j))
        j->preview = false; /* It is all there is to see. */
    for (int k = 0; k < 64; k++) {
        int x = zigzag[k] & 7, y = zigzag[k] >> 3;
        j->place[k] = (uint8_t)(x < j->side && y < j->side ? y * j->side + x : NOWHERE);
    }
    return true;
}

/* The rows of pixels in the row of units that was read, `stride` bytes from one block to the
 * next. */
static void show_units(picture_t *p, jpeg_t *j, uint32_t stride)
{
    sink_t *s = &p->sink;
    uint32_t unit = 8u / j->side, top = j->row * 8 * j->v_most;
    int last[3] = {-1, -1, -1};
    for (uint32_t r = 0; r < (uint32_t)j->side * j->v_most; r++) {
        uint32_t y = top + r * unit;
        if (y >= j->y1)
            break;
        if (y + unit <= j->y0)
            continue;
        for (int i = 0; i < j->parts; i++) {
            const part_t *c = &j->part[i];
            int line = (int)(r * c->v / j->v_most);
            if (line == last[i])
                continue;
            last[i] = line;
            const uint8_t *from = c->cells + (uint32_t)(line / j->side) * c->count * stride +
                                  (uint32_t)(line % j->side * j->side);
            picture_sink_begin(s, i, c->from * j->side, (uint32_t)(j->h_most / c->h) * unit);
            for (uint32_t k = 0; k < c->count; k++, from += stride)
                picture_sink_feed(s, i, from, 1, j->side);
            picture_sink_end(s, i);
            p->work -= (int32_t)(c->count * j->side / 12 + 4);
        }
        picture_sink_down(s, y, y + unit);
        p->work -= 12;
    }
}

/* --- One scan --- */

static void keep_mark(jpeg_t *j)
{
    const scan_t *s = j->scan[0];
    uint32_t i = j->row / j->marks_every;
    if (j->row % j->marks_every || i != j->marks_have || i >= MARKS)
        return;
    mark_t *m = &j->marks[i];
    *m = (mark_t){pieces_at(&s->bits.in), s->bits.bits, s->todo, s->bits.left, s->bits.made_up,
                  {s->before[0], s->before[1], s->before[2]}, s->bits.marker, s->bits.stopped};
    j->marks_have++;
}

static void go_to_mark(jpeg_t *j)
{
    scan_t *s = j->scan[0];
    uint32_t i = j->row0 / j->marks_every;
    if (!j->marks_have)
        return;
    i = i < j->marks_have ? i : j->marks_have - 1;
    const mark_t *m = &j->marks[i];
    pieces_seek(&s->bits.in, m->at);
    s->bits.bits = m->bits;
    s->bits.left = m->left;
    s->bits.made_up = m->made_up;
    s->bits.marker = m->marker;
    s->bits.stopped = m->stopped;
    s->todo = m->todo;
    memcpy(s->before, m->before, sizeof s->before);
    j->row = i * j->marks_every;
}

static void begin_paint(jpeg_t *j)
{
    set_codes(j, j->scan[0]);
    go_to_mark(j);
    j->stage = PAINT;
}

static picture_result_t paint(picture_t *p, jpeg_t *j)
{
    scan_t *s = j->scan[0];
    int16_t c[64];
    while (j->row < j->row1) {
        if (!j->unit)
            keep_mark(j);
        for (; j->unit < j->units; j->unit++) {
            if (p->work <= 0)
                return PICTURE_MORE;
            bool shows = j->row >= j->row0 && j->unit >= j->unit0 && j->unit < j->unit1;
            if (!unit_begins(p, s))
                return PICTURE_DAMAGED;
            for (int i = 0; i < j->parts; i++) {
                const part_t *part = &j->part[s->part[i]];
                const uint16_t *quant = j->own[s->part[i]];
                for (uint32_t k = 0; k < (uint32_t)part->h * part->v; k++) {
                    int more = block(p, j, s, i, shows ? c : NULL, quant);
                    if (more < 0)
                        return PICTURE_DAMAGED;
                    p->work -= 3;
                    if (!shows)
                        continue;
                    uint32_t x = (j->unit - j->unit0) * part->h + k % part->h;
                    uint32_t size = (uint32_t)(j->side * j->side);
                    uint8_t *out = part->cells + (k / part->h * part->count + x) * size;
                    if (more) {
                        picture_idct(j->side, c, out);
                        p->work -= (int32_t)(size / 12);
                    } else {
                        int v = ((c[0] + 4) >> 3) + 128;
                        memset(out, v < 0 ? 0 : v > 255 ? 255 : v, size);
                    }
                }
            }
        }
        if (j->row >= j->row0)
            show_units(p, j, (uint32_t)(j->side * j->side));
        j->unit = 0;
        j->row++;
    }
    return PICTURE_DONE;
}

/* --- Several scans --- */

typedef enum { PART_MORE, PART_READ, PART_BROKEN } part_result_t;

/* Goes on with one scan's part of the row of units. */
static part_result_t read_part(picture_t *p, jpeg_t *j, scan_t *s, bool shows)
{
    uint32_t cell = (uint32_t)(j->side * j->side) * 2;
    bool alone = s->parts == 1;
    const part_t *one = &j->part[s->part[0]];
    uint32_t units = alone ? one->across : j->units;
    uint32_t v = alone ? one->v : 1;
    for (; j->line < v; j->line++, j->unit = 0) {
        if (alone && j->row * v + j->line >= one->down)
            break;
        for (; j->unit < units; j->unit++) {
            if (p->work <= 0)
                return PART_MORE;
            if (!unit_begins(p, s))
                return PART_BROKEN;
            for (int i = 0; i < s->parts; i++) {
                const part_t *part = &j->part[s->part[i]];
                uint32_t h = alone ? 1 : part->h, blocks = alone ? 1 : (uint32_t)part->h * part->v;
                for (uint32_t k = 0; k < blocks; k++) {
                    uint32_t x = j->unit * h + k % h, y = j->line + k / h;
                    int16_t *c = NULL;
                    if (shows && x >= part->from && x < part->from + part->count)
                        c = (int16_t *)(void *)(part->cells +
                                                (y * part->count + x - part->from) * cell);
                    uint32_t *nonzero =
                        part->known + (j->progressive && j->side > 1 ? 2 * (y * part->columns + x) : 0);
                    p->work -= 2;
                    if (j->progressive ? !block_part(p, j, s, i, c, nonzero)
                                       : block(p, j, s, i, c, NULL) < 0)
                        return PART_BROKEN;
                }
            }
        }
    }
    return PART_READ;
}

static void to_pixels(picture_t *p, jpeg_t *j)
{
    uint32_t cell = (uint32_t)(j->side * j->side) * 2;
    for (int i = 0; i < j->parts; i++) {
        const part_t *part = &j->part[i];
        const uint16_t *quant = j->own[i];
        uint8_t *at = part->cells;
        for (uint32_t n = part->count * part->v; n; n--, at += cell) {
            const int16_t *from = (const int16_t *)(const void *)at;
            int16_t c[64];
            for (int k = 0; k < 64; k++)
                if (j->place[k] != NOWHERE)
                    c[j->place[k]] = scaled(from[j->place[k]], quant[k]);
            picture_idct(j->side, c, at);
        }
        p->work -= (int32_t)(part->count * part->v * cell / 16);
    }
}

static picture_result_t paint_rows(picture_t *p, jpeg_t *j)
{
    uint32_t cell = (uint32_t)(j->side * j->side) * 2;
    while (j->row < j->row1) {
        bool shows = j->row >= j->row0;
        for (; j->next_scan < j->scans; j->next_scan++) {
            scan_t *s = j->scan[j->next_scan];
            if (p->work <= 0)
                return PICTURE_MORE;
            if (!j->next_scan && !j->reading)
                for (int i = 0; i < j->parts; i++) {
                    part_t *c = &j->part[i];
                    memset(c->cells, 0, (size_t)c->count * c->v * cell);
                    if (j->progressive && j->side > 1)
                        memset(c->known, 0, (size_t)c->columns * c->v * 8);
                    p->work -= (int32_t)((c->count * cell + c->columns * 8) * c->v / 256 + 4);
                }
            if (!s->used || s->dead)
                continue;
            if (!j->reading) {
                set_codes(j, s);
                p->work -= 20 * s->parts;
                j->line = j->unit = 0;
                j->reading = true;
            }
            part_result_t r = read_part(p, j, s, shows);
            if (p->lost)
                return PICTURE_LOST;
            if (r == PART_MORE)
                return PICTURE_MORE;
            /* When this one is broken the others still give a picture, only a coarser one. */
            if (r == PART_BROKEN)
                s->dead = j->damaged = true;
            j->reading = false;
        }
        if (shows) {
            to_pixels(p, j);
            show_units(p, j, cell);
        }
        j->next_scan = 0;
        j->row++;
    }
    return j->damaged && !j->preview ? PICTURE_DAMAGED : PICTURE_DONE;
}

/* Whether every component has a scan with its first coefficients. */
static bool all_begun(const jpeg_t *j)
{
    int parts = 0;
    for (int i = 0; i < j->scans; i++)
        for (int k = 0; k < j->scan[i]->parts && !j->scan[i]->first && !j->scan[i]->high; k++)
            parts |= 1 << j->scan[i]->part[k];
    return parts == (1 << j->parts) - 1;
}

/* Skips the data of a scan, then reads up to the next one. True when there is no more, false after
 * one, or when the step is over. A view may be drawn in between, so all it needs is kept. */
static bool survey(picture_t *p, jpeg_t *j)
{
    pieces_t *in = &j->search;
    while (!j->segments) {
        if (p->work <= 0)
            return false;
        const uint8_t *mark =
            in->next < in->count ? memchr(in->data + in->next, 0xFF, in->count - in->next) : NULL;
        if (!mark) {
            in->next = in->count;
            if (!picture_pieces_more(p, in))
                return j->damaged = true; /* Scans may be missing. */
            continue;
        }
        in->next = (uint16_t)(mark - in->data + 1);
        int c = next_byte(p, in);
        if (c < 0)
            return j->damaged = true;
        if (c == 0xFF)
            in->next--;
        else if (c && (c < 0xD0 || c > 0xD7)) {
            j->at = pieces_at(in) - 2;
            j->segments = 1;
        }
    }
    found_t r = WENT_ON;
    p->used = j->kept;
    while (r == WENT_ON && j->segments <= 2000) {
        if (p->work <= 0)
            return false;
        r = segment(p, j);
        j->kept = p->used;
        j->segments++;
    }
    if (r != AT_SCAN) {
        if (r != AT_END) /* Broken, or more scans than there is room for. */
            j->damaged = true;
        return true;
    }
    j->segments = 0;
    pieces_seek(in, j->scan[j->scans - 1]->at);
    return false;
}

static picture_result_t step(picture_t *p, jpeg_t *j)
{
    while (p->work > 0) {
        picture_result_t r;
        switch (j->stage) {
        case THUMB: {
            uint32_t w = j->w, h = j->h;
            r = header(p, j->thumb_at, j->thumb_at + j->thumb_size);
            if (p->lost)
                return PICTURE_LOST;
            /* Some cameras put black bars around it. */
            int64_t off = (int64_t)j->w * h - (int64_t)j->h * w;
            if (r != PICTURE_MORE || !j->straight || j->w < 32 || j->h < 32 ||
                (off < 0 ? -off : off) * 40 > (int64_t)j->w * h || !plan(p, j))
                j->stage = REOPEN;
            else
                begin_paint(j);
            return PICTURE_MORE; /* One header in a step is enough. */
        }
        case REOPEN:
            r = header(p, 0, p->source.size);
            if (r != PICTURE_MORE)
                return r;
            j->stage = PLAN;
            return PICTURE_MORE;
        case PLAN:
            j->preview = !j->straight && !j->surveyed;
            if (j->preview && (!j->progressive || !all_begun(j))) {
                j->stage = SURVEY;
                break;
            }
            if (!plan(p, j))
                return PICTURE_LARGE;
            if (j->straight)
                begin_paint(j);
            else if (all_begun(j))
                j->stage = WHOLE_PAINT;
            else
                return PICTURE_DAMAGED;
            break;
        case SURVEY:
            j->surveyed = survey(p, j);
            if (p->lost)
                return PICTURE_LOST;
            if (j->surveyed || (j->progressive && !p->sink.painted && all_begun(j)))
                j->stage = PLAN;
            break;
        case PAINT:
            r = paint(p, j);
            if (r == PICTURE_MORE)
                return r;
            if (!j->base || p->lost)
                return r;
            j->stage = REOPEN;
            return PICTURE_MORE;
        case WHOLE_PAINT:
            r = paint_rows(p, j);
            if (r != PICTURE_DONE || !j->preview)
                return r;
            j->stage = SURVEY;
            break;
        }
    }
    return PICTURE_MORE;
}

picture_result_t picture_jpeg_step(picture_t *p)
{
    jpeg_t *j = p->state;
    picture_result_t r = step(p, j);
    if (p->lost)
        j->kept = 0; /* What was being read is incomplete. The next view starts over. */
    return r;
}
