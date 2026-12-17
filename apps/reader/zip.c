/* ZIP archives and the deflate format inside them: PKWARE's APPNOTE and RFC 1951. Only what an
 * EPUB needs: stored and deflated entries, no ZIP64, no encryption. Every number from the file is
 * checked against the size of the file before it is used. */
#include <string.h>

#include "reader.h"

enum { HEADER, STORED, CODES, DONE, BROKEN_ };
enum { HEADER_COST = 256 };

/* --- Input --- */

void input_start(input_t *in, os_file_t *file, uint32_t from, uint32_t size)
{
    in->file = file;
    in->left = size;
    in->at = in->end = 0;
    in->failed = !os_seek(file, from);
    in->shared = false;
}

void input_shared(input_t *in, os_file_t *file, uint32_t from, uint32_t size)
{
    in->file = file;
    in->left = size;
    in->at = in->end = 0;
    in->next = from;
    in->failed = false;
    in->shared = true;
}

static bool refill(input_t *in)
{
    if (in->failed || !in->left)
        return in->failed = true, false;
    size_t want = in->left < INPUT ? in->left : INPUT;
    if (in->shared && !os_seek(in->file, in->next))
        return in->failed = true, false;
    size_t got = os_read(in->file, in->data, want);
    if (!got)
        return in->failed = true, false;
    in->next += (uint32_t)got;
    in->left -= (uint32_t)got;
    in->at = 0;
    in->end = (uint16_t)got;
    return true;
}

uint8_t input_byte(input_t *in)
{
    if (in->at == in->end && !refill(in))
        return 0;
    return in->data[in->at++];
}

bool input_skip(input_t *in, uint32_t n)
{
    uint32_t here = (uint32_t)(in->end - in->at);
    if (n <= here) {
        in->at = (uint16_t)(in->at + n);
        return true;
    }
    n -= here;
    in->at = in->end;
    if (n > in->left)
        return in->failed = true, false;
    in->left -= n;
    if (in->shared) {
        in->next += n;
        return true;
    }
    /* The file is at the end of what was read, so a relative jump is enough. */
    for (; n; n -= n < INPUT ? n : INPUT)
        if (os_read(in->file, in->data, n < INPUT ? n : INPUT) != (n < INPUT ? n : INPUT))
            return in->failed = true, false;
    return true;
}

/* --- Inflate --- */

/* RFC 1951, section 3.2.5. */
static const uint16_t length_base[29] = {3,  4,  5,  6,   7,   8,   9,   10,  11, 13,
                                         15, 17, 19, 23,  27,  31,  35,  43,  51, 59,
                                         67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint8_t length_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                         2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t dist_base[30] = {
    1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
    193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uint8_t dist_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                       6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
/* The order in which the lengths of the code length code come, section 3.2.7. */
static const uint8_t length_order[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                         11, 4,  12, 3, 13, 2, 14, 1, 15};

void inflate_start(inflate_t *z, os_file_t *file, uint32_t from, uint32_t size, int method)
{
    input_start(&z->in, file, from, size);
    z->bits = 0;
    z->count = 0;
    z->state = method == 8 ? HEADER : method == 0 ? STORED : BROKEN_;
    z->method = (uint8_t)method;
    z->last = method == 0;
    z->stored = size;
    z->copy = 0;
    z->made = 0;
}

static uint32_t bits(inflate_t *z, int n)
{
    while (z->count < n) {
        z->bits |= (uint32_t)input_byte(&z->in) << z->count;
        z->count += 8;
    }
    uint32_t v = z->bits & ((1u << n) - 1);
    z->bits >>= n;
    z->count = (uint8_t)(z->count - n);
    return v;
}

/* Canonical codes from code lengths, section 3.2.2: symbols sorted by length, then by value.
 * False when the lengths promise more codes than exist. */
static bool build(uint16_t *count, uint16_t *symbol, const uint8_t *length, int n)
{
    uint16_t offset[16];
    memset(count, 0, 16 * sizeof *count);
    for (int i = 0; i < n; i++)
        count[length[i]]++;
    count[0] = 0;
    int left = 1;
    for (int len = 1; len < 16; len++) {
        left = left * 2 - count[len];
        if (left < 0)
            return false;
    }
    offset[1] = 0;
    for (int len = 1; len < 15; len++)
        offset[len + 1] = (uint16_t)(offset[len] + count[len]);
    for (int i = 0; i < n; i++)
        if (length[i])
            symbol[offset[length[i]]++] = (uint16_t)i;
    return true;
}

/* Codes of up to 8 bits found at once from the next 8 bits. The stream holds codes from their
 * most significant bit, so the bits are reversed. */
static void build_fast(uint16_t *fast, const uint16_t *count, const uint16_t *symbol)
{
    memset(fast, 0, 256 * sizeof *fast);
    unsigned code = 0, k = 0;
    for (unsigned len = 1; len <= 8; len++) {
        for (unsigned i = 0; i < count[len]; i++, k++, code++) {
            unsigned reversed = 0;
            for (unsigned b = 0; b < len; b++)
                reversed |= (code >> b & 1) << (len - 1 - b);
            for (unsigned high = 0; high < 1u << (8 - len); high++)
                fast[reversed | high << len] = (uint16_t)(len << 9 | symbol[k]);
        }
        code <<= 1;
    }
}

/* Reads one code, at once when it is short, else bit by bit. Codes are packed starting with
 * their most significant bit. */
static int decode(inflate_t *z, const uint16_t *count, const uint16_t *symbol, const uint16_t *fast)
{
    if (fast) {
        /* Only bytes that are there, so that the end of the input is not read too early. */
        while (z->count <= 24 && (z->in.at < z->in.end || z->in.left)) {
            z->bits |= (uint32_t)input_byte(&z->in) << z->count;
            z->count += 8;
        }
        unsigned e = z->count >= 8 ? fast[z->bits & 255] : 0;
        if (e) {
            z->bits >>= e >> 9;
            z->count = (uint8_t)(z->count - (e >> 9));
            return (int)(e & 511);
        }
    }
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= (int)bits(z, 1);
        int n = count[len];
        if (code - first < n)
            return symbol[index + code - first];
        index += n;
        first = (first + n) << 1;
        code <<= 1;
    }
    return -1;
}

static bool fixed_codes(inflate_t *z)
{
    uint8_t length[288];
    memset(length, 8, 144);
    memset(length + 144, 9, 112);
    memset(length + 256, 7, 24);
    memset(length + 280, 8, 8);
    build(z->lit_count, z->lit_symbol, length, 288);
    build_fast(z->lit_fast, z->lit_count, z->lit_symbol);
    memset(length, 5, 30);
    return build(z->dist_count, z->dist_symbol, length, 30);
}

static bool dynamic_codes(inflate_t *z)
{
    uint8_t length[320];
    int lits = (int)bits(z, 5) + 257, dists = (int)bits(z, 5) + 1, codes = (int)bits(z, 4) + 4;
    if (lits > 286 || dists > 30)
        return false;
    memset(length, 0, 19);
    for (int i = 0; i < codes; i++)
        length[length_order[i]] = (uint8_t)bits(z, 3);
    if (!build(z->lit_count, z->lit_symbol, length, 19))
        return false;
    build_fast(z->lit_fast, z->lit_count, z->lit_symbol);
    for (int i = 0; i < lits + dists;) {
        int symbol = decode(z, z->lit_count, z->lit_symbol, z->lit_fast);
        if (symbol < 0 || z->in.failed)
            return false;
        if (symbol < 16) {
            length[i++] = (uint8_t)symbol;
            continue;
        }
        int repeat, value = 0;
        if (symbol == 16) {
            if (!i)
                return false;
            value = length[i - 1];
            repeat = 3 + (int)bits(z, 2);
        } else {
            repeat = symbol == 17 ? 3 + (int)bits(z, 3) : 11 + (int)bits(z, 7);
        }
        if (i + repeat > lits + dists)
            return false;
        memset(length + i, value, (size_t)repeat);
        i += repeat;
    }
    if (!length[256])
        return false;
    if (!build(z->lit_count, z->lit_symbol, length, lits))
        return false;
    build_fast(z->lit_fast, z->lit_count, z->lit_symbol);
    return build(z->dist_count, z->dist_symbol, length + lits, dists);
}

static void put(inflate_t *z, uint8_t b)
{
    z->window[z->made++ & (WINDOW - 1)] = b;
}

static bool block_header(inflate_t *z)
{
    z->last = bits(z, 1);
    int type = (int)bits(z, 2);
    if (type == 0) {
        /* The rest of the byte is padding. Whole bytes read ahead are the data. */
        z->bits >>= z->count & 7;
        z->count = (uint8_t)(z->count & ~7);
        uint32_t length = bits(z, 16), check = bits(z, 16);
        if ((length ^ check) != 0xFFFF)
            return false;
        z->stored = length;
        z->state = STORED;
        return true;
    }
    z->state = CODES;
    return type == 1 ? fixed_codes(z) : type == 2 && dynamic_codes(z);
}

flow_t inflate_run(inflate_t *z, uint32_t budget)
{
    /* Each byte made costs one, and a block header as much as building its codes, so that a
     * stream of empty blocks cannot hold a frame. */
    int32_t left = (int32_t)budget;
    while (left > 0) {
        if (z->in.failed)
            z->state = BROKEN_;
        if (z->copy) {
            uint32_t from = z->made - z->distance;
            for (; z->copy && left > 0; z->copy--, left--)
                put(z, z->window[from++ & (WINDOW - 1)]);
            continue;
        }
        switch (z->state) {
        case HEADER:
            left -= HEADER_COST;
            if (!block_header(z) || z->in.failed)
                z->state = BROKEN_;
            break;
        case STORED:
            if (!z->stored) {
                z->state = z->last ? DONE : HEADER;
                break;
            }
            put(z, z->count >= 8 ? (uint8_t)bits(z, 8) : input_byte(&z->in));
            z->stored--;
            left--;
            break;
        case CODES: {
            int symbol = decode(z, z->lit_count, z->lit_symbol, z->lit_fast);
            if (symbol < 256) {
                if (symbol < 0)
                    z->state = BROKEN_;
                else
                    put(z, (uint8_t)symbol);
                left--;
                break;
            }
            if (symbol == 256) {
                z->state = z->last ? DONE : HEADER;
                break;
            }
            symbol -= 257;
            if (symbol >= 29) {
                z->state = BROKEN_;
                break;
            }
            int length = length_base[symbol] + (int)bits(z, length_extra[symbol]);
            int d = decode(z, z->dist_count, z->dist_symbol, NULL);
            if (d < 0 || d >= 30) {
                z->state = BROKEN_;
                break;
            }
            uint32_t distance = dist_base[d] + bits(z, dist_extra[d]);
            if (distance > z->made) {
                z->state = BROKEN_;
                break;
            }
            z->copy = (uint16_t)length;
            z->distance = (uint16_t)distance;
            break;
        }
        case DONE:
            return ENDED;
        default:
            return FAILED;
        }
    }
    return z->state == DONE && !z->copy ? ENDED : z->state == BROKEN_ ? FAILED : GOES_ON;
}

/* --- The archive --- */

enum { END_SIZE = 22, END_SEARCH = 65535 + END_SIZE, LOCAL_SIZE = 30, CENTRAL_SIZE = 46 };

static uint32_t le(const uint8_t *p, int bytes)
{
    uint32_t v = 0;
    for (int i = bytes - 1; i >= 0; i--)
        v = v << 8 | p[i];
    return v;
}

/* The end record is somewhere in the last 64 KB, after a comment. It is searched for from the
 * end, a piece at a time. */
flow_t zip_find_end(zip_t *zip, input_t *in, os_file_t *file, uint32_t size, uint32_t *searched)
{
    if (size < END_SIZE)
        return FAILED;
    uint32_t limit = size < END_SEARCH ? size : END_SEARCH;
    for (int chunk = 0; chunk < 8 && *searched < limit; chunk++) {
        /* Pieces overlap by the size of the record, so one that is cut in two is still found. */
        uint32_t end = size - *searched, start = end > INPUT ? end - INPUT : 0;
        if (size - start > limit)
            start = size - limit;
        uint32_t n = end - start;
        if (!os_seek(file, start) || os_read(file, in->data, n) != n)
            return FAILED;
        for (int i = (int)n - END_SIZE; i >= 0; i--) {
            const uint8_t *p = in->data + i;
            if (le(p, 4) != 0x06054b50)
                continue;
            uint32_t at = start + (uint32_t)i;
            zip->size = size;
            zip->entries = le(p + 10, 2);
            zip->directory_size = le(p + 12, 4);
            zip->directory = le(p + 16, 4);
            if (zip->directory > at || zip->directory_size > at - zip->directory)
                return FAILED;
            return ENDED;
        }
        if (start == size - limit)
            return FAILED;
        *searched = size - start - (END_SIZE - 1);
    }
    return *searched < limit ? GOES_ON : FAILED;
}

void zip_rewind(zip_t *zip, input_t *in, os_file_t *file)
{
    zip->next = 0;
    zip->next_at = zip->directory;
    input_start(in, file, zip->directory, zip->directory_size);
}

flow_t zip_next(zip_t *zip, input_t *in, zip_entry_t *entry)
{
    if (zip->next >= zip->entries)
        return ENDED;
    uint8_t h[CENTRAL_SIZE];
    for (int i = 0; i < CENTRAL_SIZE; i++)
        h[i] = input_byte(in);
    if (in->failed || le(h, 4) != 0x02014b50)
        return FAILED;
    uint32_t name = le(h + 28, 2), extra = le(h + 30, 2), comment = le(h + 32, 2);
    entry->local = le(h + 42, 4);
    uint32_t hh = HASH_START;
    for (uint32_t i = 0; i < name; i++) {
        uint8_t b = input_byte(in);
        hh = hash(&b, 1, hh);
    }
    entry->name_hash = hh;
    entry->bytes = CENTRAL_SIZE + name + extra + comment;
    if (!input_skip(in, extra + comment) || in->failed)
        return FAILED;
    zip->next++;
    return GOES_ON;
}

/* The data of an entry, from its local header. Its sizes are there too, unless they follow the
 * data. Deflate ends by itself, so then everything up to the directory may be read. */
bool zip_local(const zip_t *zip, os_file_t *file, uint32_t local, uint8_t *scratch, zip_data_t *d)
{
    if (local > zip->directory || zip->directory - local < LOCAL_SIZE)
        return false;
    if (!os_seek(file, local) || os_read(file, scratch, LOCAL_SIZE) != LOCAL_SIZE ||
        le(scratch, 4) != 0x04034b50)
        return false;
    uint32_t flags = le(scratch + 6, 2);
    d->method = (int)le(scratch + 8, 2);
    d->locked = flags & 1;
    d->at = local + LOCAL_SIZE + le(scratch + 26, 2) + le(scratch + 28, 2);
    if (d->at > zip->directory)
        return false;
    d->packed = flags & 8 ? zip->directory - d->at : le(scratch + 18, 4);
    if (flags & 8 && d->method != 8)
        return false;
    return d->packed <= zip->directory - d->at && (d->method == 0 || d->method == 8);
}
