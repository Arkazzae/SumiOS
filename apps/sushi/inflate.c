/* gzip (RFC 1952) and zlib (RFC 1950) around inflate (RFC 1951). The output is its own window. */
#include "parts.h"

#include <string.h>

typedef struct {
    const uint8_t *in;
    size_t n, at;
    uint32_t hold;
    unsigned bits; /* In `hold`, fewer than 8 between two calls of take(). */
    bool dry;      /* The data ended too early. */
    uint8_t *out;
    size_t cap, made, start; /* `start` is where the member begins: nothing before it is copied. */
} unpack_t;

/* How many codes there are of each length, and the symbols in the order of their codes. */
typedef struct {
    uint16_t count[16], *symbol;
} codes_t;

static unsigned take(unpack_t *u, unsigned n)
{
    while (u->bits < n) {
        if (u->at >= u->n) {
            u->dry = true;
            return 0;
        }
        u->hold |= (uint32_t)u->in[u->at++] << u->bits;
        u->bits += 8;
    }
    unsigned v = u->hold & ((1u << n) - 1);
    u->hold >>= n;
    u->bits -= n;
    return v;
}

/* False for lengths that no encoder makes: too many codes, or too few. One code alone is allowed. */
static bool codes(codes_t *c, const uint8_t *length, int n, bool alone)
{
    uint16_t at[16];
    int room = 1, longest = 0;
    memset(c->count, 0, sizeof c->count);
    for (int i = 0; i < n; i++)
        c->count[length[i]]++;
    c->count[0] = 0;
    at[0] = 0;
    for (int i = 1; i < 16; i++) {
        room = room * 2 - c->count[i];
        if (room < 0)
            return false;
        if (c->count[i])
            longest = i;
        at[i] = (uint16_t)(at[i - 1] + c->count[i - 1]);
    }
    if (room && !(alone && longest <= 1))
        return false;
    for (int i = 0; i < n; i++)
        if (length[i])
            c->symbol[at[length[i]]++] = (uint16_t)i;
    return true;
}

static int symbol(unpack_t *u, const codes_t *c)
{
    int code = 0, first = 0, index = 0;
    for (int length = 1; length < 16; length++) {
        code |= (int)take(u, 1);
        if (u->dry)
            return -1;
        int count = c->count[length];
        if (code - count < first)
            return c->symbol[index + code - first];
        index += count;
        first = (first + count) * 2;
        code *= 2;
    }
    return -1;
}

static bool lengths(unpack_t *u, uint8_t *length, int total, codes_t *c)
{
    for (int i = 0; i < total;) {
        int s = symbol(u, c), again;
        uint8_t v = 0;
        if (s < 0)
            return false;
        if (s < 16) {
            length[i++] = (uint8_t)s;
            continue;
        }
        if (s == 16) {
            if (!i)
                return false;
            v = length[i - 1];
            again = 3 + (int)take(u, 2);
        } else {
            again = s == 17 ? 3 + (int)take(u, 3) : 11 + (int)take(u, 7);
        }
        if (u->dry || again > total - i)
            return false;
        while (again--)
            length[i++] = v;
    }
    return true;
}

/* The codes of a block of type 1 or 2. */
static bool tables(unpack_t *u, bool own, codes_t *letters, codes_t *distances)
{
    static const uint8_t order[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    uint8_t length[320];
    int l = 288, d = 32;
    if (own) {
        l = (int)take(u, 5) + 257;
        d = (int)take(u, 5) + 1;
        int k = (int)take(u, 4) + 4;
        if (u->dry || l > 286 || d > 30)
            return false;
        memset(length, 0, 19);
        for (int i = 0; i < k; i++)
            length[order[i]] = (uint8_t)take(u, 3);
        if (u->dry || !codes(letters, length, 19, false) || !lengths(u, length, l + d, letters))
            return false;
        if (!length[256])
            return false; /* Nothing would end the block. */
    } else {
        for (int i = 0; i < 288; i++)
            length[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        memset(length + 288, 5, 32);
    }
    return codes(letters, length, l, true) && codes(distances, length + l, d, true);
}

static int stored(unpack_t *u)
{
    u->hold = 0;
    u->bits = 0;
    if (u->n - u->at < 4) {
        u->dry = true;
        return OP_REFUSED;
    }
    const uint8_t *p = u->in + u->at;
    size_t n = p[0] | (size_t)p[1] << 8;
    if ((n ^ 0xffff) != (p[2] | (size_t)p[3] << 8))
        return OP_REFUSED;
    u->at += 4;
    if (n > u->n - u->at) {
        u->dry = true;
        return OP_REFUSED;
    }
    if (n > u->cap - u->made)
        return OP_TOO_LONG;
    memcpy(u->out + u->made, u->in + u->at, n);
    u->at += n;
    u->made += n;
    return 0;
}

static int block(unpack_t *u, bool own)
{
    static const uint16_t length_of[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                         31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t length_more[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                          2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t distance_of[] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                           33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                           1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    uint16_t space[288 + 32];
    codes_t letters = {.symbol = space}, distances = {.symbol = space + 288};
    if (!tables(u, own, &letters, &distances))
        return OP_REFUSED;
    for (;;) {
        int s = symbol(u, &letters);
        if (s < 0)
            return OP_REFUSED;
        if (s == 256)
            return 0;
        if (s < 256) {
            if (u->made == u->cap)
                return OP_TOO_LONG;
            u->out[u->made++] = (uint8_t)s;
            continue;
        }
        s -= 257;
        if (s > 28)
            return OP_REFUSED;
        size_t n = length_of[s] + take(u, length_more[s]);
        s = symbol(u, &distances);
        if (s < 0 || s > 29)
            return OP_REFUSED;
        size_t back = distance_of[s] + take(u, s < 4 ? 0 : (unsigned)s / 2 - 1);
        if (u->dry || back > u->made - u->start)
            return OP_REFUSED;
        for (; n; n--, u->made++) {
            if (u->made == u->cap)
                return OP_TOO_LONG;
            u->out[u->made] = u->out[u->made - back];
        }
    }
}

static int inflate(unpack_t *u)
{
    unsigned last;
    u->hold = 0;
    u->bits = 0;
    u->start = u->made;
    do {
        last = take(u, 1);
        unsigned type = take(u, 2);
        if (u->dry || type == 3)
            return OP_REFUSED;
        int r = type ? block(u, type == 2) : stored(u);
        if (r)
            return r;
    } while (!last);
    return 0;
}

/* The next `n` bytes as a number, the first one lowest. */
static uint32_t field(unpack_t *u, int n)
{
    uint32_t v = 0;
    for (int i = 0; i < n; i++, u->at++) {
        if (u->at >= u->n) {
            u->dry = true;
            return 0;
        }
        v |= (uint32_t)u->in[u->at] << 8 * i;
    }
    return v;
}

static int member(unpack_t *u)
{
    size_t head = u->at;
    if (field(u, 3) != 0x088b1f) {
        u->at = u->dry ? u->at : head + 1;
        return OP_REFUSED;
    }
    unsigned flags = field(u, 1);
    if (flags & 0xe0)
        return OP_REFUSED;
    field(u, 4); /* The time, then how it was made and on what system. */
    field(u, 2);
    if (flags & 4) {
        size_t more = field(u, 2);
        if (more > u->n - u->at)
            u->dry = true;
        else
            u->at += more;
    }
    for (unsigned text = 8; text <= 16; text *= 2) /* The name and the comment, up to a zero. */
        while ((flags & text) && !u->dry && field(u, 1))
            ;
    if (u->dry)
        return OP_REFUSED;
    if (flags & 2) {
        uint32_t want = op_crc32(0, u->in + head, u->at - head) & 0xffff;
        if (field(u, 2) != want)
            return OP_REFUSED;
    }
    int r = inflate(u);
    if (r)
        return r;
    size_t made = u->made - u->start;
    uint32_t want = op_crc32(0, u->out + u->start, made);
    if (field(u, 4) != want || u->dry)
        return OP_REFUSED;
    return field(u, 4) != (uint32_t)made || u->dry ? OP_REFUSED : 0;
}

static int zlib(unpack_t *u)
{
    unsigned method = field(u, 1);
    if (u->dry || (method & 15) != 8 || method >> 4 > 7)
        return OP_REFUSED;
    unsigned flags = field(u, 1);
    if (u->dry || (method << 8 | flags) % 31 || flags & 32) /* 32 asks for a dictionary. */
        return OP_REFUSED;
    int r = inflate(u);
    if (r)
        return r;
    uint32_t a = 1, b = 0, want = 0;
    for (size_t i = 0; i < u->made; i++) {
        a = (a + u->out[i]) % 65521;
        b = (b + a) % 65521;
    }
    for (int i = 0; i < 4; i++)
        want = want << 8 | field(u, 1);
    return want != (b << 16 | a) || u->dry ? OP_REFUSED : 0;
}

int op_gunzip(const uint8_t *in, size_t n, uint8_t *out, size_t cap, int *bad)
{
    unpack_t u = {.in = in, .n = n, .out = out, .cap = cap};
    bool gzip = n && in[0] == 0x1f;
    int r;
    do {
        r = gzip ? member(&u) : zlib(&u);
        if (gzip && !r && u.at < n && !in[u.at]) { /* Zeros after the last one, as on tapes. */
            while (u.at < n && !in[u.at])
                u.at++;
            if (u.at < n)
                r = OP_REFUSED, u.at++;
            break;
        }
    } while (!r && gzip && u.at < n);
    if (!r && u.at < n)
        r = OP_REFUSED, u.at++;
    if (r == OP_REFUSED && !u.dry && u.at)
        *bad = (int)u.at - 1; /* The last byte that was looked at. */
    return r ? r : (int)u.made;
}
