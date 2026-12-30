/* CRC-32, MD5 (RFC 1321), SHA-1 (RFC 3174), SHA-2 (RFC 6234) and HMAC (RFC 2104). */
#include "parts.h"

#include <string.h>

uint32_t op_crc32(uint32_t crc, const uint8_t *data, size_t n)
{
    static const uint32_t nibble[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
    };
    crc = ~crc;
    while (n--) {
        crc ^= *data++;
        crc = crc >> 4 ^ nibble[crc & 15];
        crc = crc >> 4 ^ nibble[crc & 15];
    }
    return ~crc;
}

static uint32_t left(uint32_t v, unsigned n)
{
    return v << n | v >> (32 - n);
}

static uint32_t right(uint32_t v, unsigned n)
{
    return v >> n | v << (32 - n);
}

static uint64_t right64(uint64_t v, unsigned n)
{
    return v >> n | v << (64 - n);
}

static uint32_t big(const uint8_t *b)
{
    return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
}

static void md5(uint32_t *h, const uint8_t *b)
{
    static const uint8_t turn[] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
    static const uint32_t k[] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
    };
    uint32_t a = h[0], x = h[1], c = h[2], d = h[3], w[16];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)b[4 * i + 3] << 24 | (uint32_t)b[4 * i + 2] << 16 | (uint32_t)b[4 * i + 1] << 8 |
               b[4 * i];
    for (int i = 0; i < 64; i++) {
        uint32_t f;
        int g;
        if (i < 16)
            f = (x & c) | (~x & d), g = i;
        else if (i < 32)
            f = (d & x) | (~d & c), g = (5 * i + 1) & 15;
        else if (i < 48)
            f = x ^ c ^ d, g = (3 * i + 5) & 15;
        else
            f = c ^ (x | ~d), g = 7 * i & 15;
        f += a + k[i] + w[g];
        a = d, d = c, c = x;
        x += left(f, turn[i / 16 * 4 + i % 4]);
    }
    h[0] += a, h[1] += x, h[2] += c, h[3] += d;
}

static void sha1(uint32_t *h, const uint8_t *b)
{
    uint32_t w[16], a = h[0], x = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
        if (i < 16)
            w[i] = big(b + 4 * i);
        else
            w[i & 15] = left(w[(i + 13) & 15] ^ w[(i + 8) & 15] ^ w[(i + 2) & 15] ^ w[i & 15], 1);
        uint32_t f = i < 20   ? ((x & c) | (~x & d)) + 0x5a827999
                     : i < 40 ? (x ^ c ^ d) + 0x6ed9eba1
                     : i < 60 ? ((x & c) | (x & d) | (c & d)) + 0x8f1bbcdc
                              : (x ^ c ^ d) + 0xca62c1d6;
        f += left(a, 5) + e + w[i & 15];
        e = d, d = c, c = left(x, 30), x = a, a = f;
    }
    h[0] += a, h[1] += x, h[2] += c, h[3] += d, h[4] += e;
}

static void sha256(uint32_t *h, const uint8_t *b)
{
    static const uint32_t k[] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    };
    uint32_t w[16], v[8];
    memcpy(v, h, sizeof v);
    for (int i = 0; i < 64; i++) {
        if (i < 16) {
            w[i] = big(b + 4 * i);
        } else {
            uint32_t p = w[(i + 1) & 15], q = w[(i + 14) & 15];
            w[i & 15] += w[(i + 9) & 15] + (right(p, 7) ^ right(p, 18) ^ p >> 3) +
                         (right(q, 17) ^ right(q, 19) ^ q >> 10);
        }
        uint32_t e = v[4], a = v[0];
        uint32_t t = v[7] + (right(e, 6) ^ right(e, 11) ^ right(e, 25)) + ((e & v[5]) ^ (~e & v[6])) +
                     k[i] + w[i & 15];
        uint32_t u = (right(a, 2) ^ right(a, 13) ^ right(a, 22)) +
                     ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
        v[7] = v[6], v[6] = v[5], v[5] = e, v[4] = v[3] + t;
        v[3] = v[2], v[2] = v[1], v[1] = a, v[0] = t + u;
    }
    for (int i = 0; i < 8; i++)
        h[i] += v[i];
}

static void sha512(uint64_t *h, const uint8_t *b)
{
    static const uint64_t k[] = {
        0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc,
        0x3956c25bf348b538, 0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118,
        0xd807aa98a3030242, 0x12835b0145706fbe, 0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2,
        0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235, 0xc19bf174cf692694,
        0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
        0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5,
        0x983e5152ee66dfab, 0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4,
        0xc6e00bf33da88fc2, 0xd5a79147930aa725, 0x06ca6351e003826f, 0x142929670a0e6e70,
        0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed, 0x53380d139d95b3df,
        0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
        0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30,
        0xd192e819d6ef5218, 0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8,
        0x19a4c116b8d2d0c8, 0x1e376c085141ab53, 0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8,
        0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373, 0x682e6ff3d6b2b8a3,
        0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
        0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b,
        0xca273eceea26619c, 0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178,
        0x06f067aa72176fba, 0x0a637dc5a2c898a6, 0x113f9804bef90dae, 0x1b710b35131c471b,
        0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc, 0x431d67c49c100d4c,
        0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817,
    };
    uint64_t w[16], v[8];
    memcpy(v, h, sizeof v);
    for (int i = 0; i < 80; i++) {
        if (i < 16) {
            w[i] = (uint64_t)big(b + 8 * i) << 32 | big(b + 8 * i + 4);
        } else {
            uint64_t p = w[(i + 1) & 15], q = w[(i + 14) & 15];
            w[i & 15] += w[(i + 9) & 15] + (right64(p, 1) ^ right64(p, 8) ^ p >> 7) +
                         (right64(q, 19) ^ right64(q, 61) ^ q >> 6);
        }
        uint64_t e = v[4], a = v[0];
        uint64_t t = v[7] + (right64(e, 14) ^ right64(e, 18) ^ right64(e, 41)) +
                     ((e & v[5]) ^ (~e & v[6])) + k[i] + w[i & 15];
        uint64_t u = (right64(a, 28) ^ right64(a, 34) ^ right64(a, 39)) +
                     ((a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]));
        v[7] = v[6], v[6] = v[5], v[5] = e, v[4] = v[3] + t;
        v[3] = v[2], v[2] = v[1], v[1] = a, v[0] = t + u;
    }
    for (int i = 0; i < 8; i++)
        h[i] += v[i];
}

bool sum_start(sum_t *s, int op)
{
    static const uint32_t first[] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    static const uint32_t first256[] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    static const uint64_t first512[] = {0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b,
                                        0xa54ff53a5f1d36f1, 0x510e527fade682d1, 0x9b05688c2b3e6c1f,
                                        0x1f83d9abfb41bd6b, 0x5be0cd19137e2179};
    memset(s, 0, sizeof *s);
    s->op = (uint8_t)op;
    if (op == MD5 || op == SHA1)
        memcpy(s->h.w, first, sizeof first);
    else if (op == SHA256)
        memcpy(s->h.w, first256, sizeof first256);
    else if (op == SHA512)
        memcpy(s->h.d, first512, sizeof first512);
    else
        return op == CRC32;
    return true;
}

static void eat(sum_t *s, const uint8_t *block)
{
    if (s->op == MD5)
        md5(s->h.w, block);
    else if (s->op == SHA1)
        sha1(s->h.w, block);
    else if (s->op == SHA256)
        sha256(s->h.w, block);
    else
        sha512(s->h.d, block);
}

void sum_add(sum_t *s, const uint8_t *data, size_t n)
{
    size_t size = s->op == SHA512 ? 128 : 64;
    s->bytes += n;
    if (s->op == CRC32) {
        s->h.w[0] = op_crc32(s->h.w[0], data, n);
        return;
    }
    while (n) {
        if (!s->fill && n >= size) {
            eat(s, data);
            data += size, n -= size;
            continue;
        }
        size_t part = size - s->fill < n ? size - s->fill : n;
        memcpy(s->block + s->fill, data, part);
        data += part, n -= part;
        s->fill = (uint8_t)(s->fill + part);
        if (s->fill == size) {
            eat(s, s->block);
            s->fill = 0;
        }
    }
}

int sum_end(sum_t *s, char out[129])
{
    static const char digits[] = "0123456789abcdef";
    int size = s->op == SHA512 ? 128 : 64, tail = size / 8;
    if (s->op != CRC32) {
        uint64_t bits = s->bytes * 8;
        s->block[s->fill++] = 0x80;
        if (s->fill > size - tail) {
            memset(s->block + s->fill, 0, (size_t)(size - s->fill));
            eat(s, s->block);
            s->fill = 0;
        }
        memset(s->block + s->fill, 0, (size_t)(size - s->fill));
        for (int i = 0; i < 8; i++)
            s->block[s->op == MD5 ? size - 8 + i : size - 1 - i] = (uint8_t)(bits >> 8 * i);
        eat(s, s->block);
    }
    int bytes = s->op == CRC32 ? 4 : s->op == MD5 ? 16 : s->op == SHA1 ? 20 : s->op == SHA256 ? 32 : 64;
    for (int i = 0; i < bytes; i++) {
        unsigned v = s->op == SHA512 ? (unsigned)(s->h.d[i / 8] >> (56 - i % 8 * 8))
                     : s->op == MD5  ? s->h.w[i / 4] >> i % 4 * 8
                                     : s->h.w[i / 4] >> (24 - i % 4 * 8);
        out[2 * i] = digits[v >> 4 & 15];
        out[2 * i + 1] = digits[v & 15];
    }
    out[2 * bytes] = '\0';
    return 2 * bytes;
}

void op_hmac(const uint8_t *key, size_t length, const uint8_t *data, size_t n, char out[129])
{
    sum_t s;
    uint8_t pad[64] = {0}, inner[32];
    memcpy(pad, key, length);
    for (int i = 0; i < 64; i++)
        pad[i] ^= 0x36;
    sum_start(&s, SHA256);
    sum_add(&s, pad, sizeof pad);
    sum_add(&s, data, n);
    sum_end(&s, out);
    for (int i = 0; i < 32; i++)
        inner[i] = (uint8_t)(s.h.w[i / 4] >> (24 - i % 4 * 8));
    for (int i = 0; i < 64; i++)
        pad[i] ^= 0x36 ^ 0x5c;
    sum_start(&s, SHA256);
    sum_add(&s, pad, sizeof pad);
    sum_add(&s, inner, sizeof inner);
    sum_end(&s, out);
}
