/* Mode 4 scanline compositor. The background is written as colours at once,
 * the sprites go over it. Sprites are found and collide without a picture too. */
#include "internal.h"

/* The eight bits of a plane as eight nibbles, the leftmost dot lowest. */
static const uint32_t nibbles[256] = {
    0x00000000, 0x10000000, 0x01000000, 0x11000000, 0x00100000, 0x10100000, 0x01100000, 0x11100000,
    0x00010000, 0x10010000, 0x01010000, 0x11010000, 0x00110000, 0x10110000, 0x01110000, 0x11110000,
    0x00001000, 0x10001000, 0x01001000, 0x11001000, 0x00101000, 0x10101000, 0x01101000, 0x11101000,
    0x00011000, 0x10011000, 0x01011000, 0x11011000, 0x00111000, 0x10111000, 0x01111000, 0x11111000,
    0x00000100, 0x10000100, 0x01000100, 0x11000100, 0x00100100, 0x10100100, 0x01100100, 0x11100100,
    0x00010100, 0x10010100, 0x01010100, 0x11010100, 0x00110100, 0x10110100, 0x01110100, 0x11110100,
    0x00001100, 0x10001100, 0x01001100, 0x11001100, 0x00101100, 0x10101100, 0x01101100, 0x11101100,
    0x00011100, 0x10011100, 0x01011100, 0x11011100, 0x00111100, 0x10111100, 0x01111100, 0x11111100,
    0x00000010, 0x10000010, 0x01000010, 0x11000010, 0x00100010, 0x10100010, 0x01100010, 0x11100010,
    0x00010010, 0x10010010, 0x01010010, 0x11010010, 0x00110010, 0x10110010, 0x01110010, 0x11110010,
    0x00001010, 0x10001010, 0x01001010, 0x11001010, 0x00101010, 0x10101010, 0x01101010, 0x11101010,
    0x00011010, 0x10011010, 0x01011010, 0x11011010, 0x00111010, 0x10111010, 0x01111010, 0x11111010,
    0x00000110, 0x10000110, 0x01000110, 0x11000110, 0x00100110, 0x10100110, 0x01100110, 0x11100110,
    0x00010110, 0x10010110, 0x01010110, 0x11010110, 0x00110110, 0x10110110, 0x01110110, 0x11110110,
    0x00001110, 0x10001110, 0x01001110, 0x11001110, 0x00101110, 0x10101110, 0x01101110, 0x11101110,
    0x00011110, 0x10011110, 0x01011110, 0x11011110, 0x00111110, 0x10111110, 0x01111110, 0x11111110,
    0x00000001, 0x10000001, 0x01000001, 0x11000001, 0x00100001, 0x10100001, 0x01100001, 0x11100001,
    0x00010001, 0x10010001, 0x01010001, 0x11010001, 0x00110001, 0x10110001, 0x01110001, 0x11110001,
    0x00001001, 0x10001001, 0x01001001, 0x11001001, 0x00101001, 0x10101001, 0x01101001, 0x11101001,
    0x00011001, 0x10011001, 0x01011001, 0x11011001, 0x00111001, 0x10111001, 0x01111001, 0x11111001,
    0x00000101, 0x10000101, 0x01000101, 0x11000101, 0x00100101, 0x10100101, 0x01100101, 0x11100101,
    0x00010101, 0x10010101, 0x01010101, 0x11010101, 0x00110101, 0x10110101, 0x01110101, 0x11110101,
    0x00001101, 0x10001101, 0x01001101, 0x11001101, 0x00101101, 0x10101101, 0x01101101, 0x11101101,
    0x00011101, 0x10011101, 0x01011101, 0x11011101, 0x00111101, 0x10111101, 0x01111101, 0x11111101,
    0x00000011, 0x10000011, 0x01000011, 0x11000011, 0x00100011, 0x10100011, 0x01100011, 0x11100011,
    0x00010011, 0x10010011, 0x01010011, 0x11010011, 0x00110011, 0x10110011, 0x01110011, 0x11110011,
    0x00001011, 0x10001011, 0x01001011, 0x11001011, 0x00101011, 0x10101011, 0x01101011, 0x11101011,
    0x00011011, 0x10011011, 0x01011011, 0x11011011, 0x00111011, 0x10111011, 0x01111011, 0x11111011,
    0x00000111, 0x10000111, 0x01000111, 0x11000111, 0x00100111, 0x10100111, 0x01100111, 0x11100111,
    0x00010111, 0x10010111, 0x01010111, 0x11010111, 0x00110111, 0x10110111, 0x01110111, 0x11110111,
    0x00001111, 0x10001111, 0x01001111, 0x11001111, 0x00101111, 0x10101111, 0x01101111, 0x11101111,
    0x00011111, 0x10011111, 0x01011111, 0x11011111, 0x00111111, 0x10111111, 0x01111111, 0x11111111
};

/* The dots of one line of a tile, four planes of a byte each. */
static inline uint32_t row_of(uint32_t planes)
{
    return nibbles[planes & 255] | nibbles[planes >> 8 & 255] << 1 |
           nibbles[planes >> 16 & 255] << 2 | nibbles[planes >> 24] << 3;
}

static inline unsigned solid_of(uint32_t planes)
{
    planes |= planes >> 16;
    return (planes | planes >> 8) & 255;
}

static inline unsigned mirrored(unsigned bits)
{
    static const uint8_t reverse[16] = {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
    return reverse[bits & 15] << 4 | reverse[bits >> 4];
}

/* Sixteen bits that start anywhere in a row of bits, the leftmost dot highest. */
static inline unsigned sixteen(const uint8_t *bits, unsigned at)
{
    bits += at >> 3;
    return (unsigned)(bits[0] << 16 | bits[1] << 8 | bits[2]) >> (8 - (at & 7)) & 0xffff;
}

enum { PRIORITY = 4096, UPPER = 2048, DOWN = 1024, ACROSS = 512 };

/* over gets a bit for each dot that hides the sprites, not yet scrolled. */
static void background(const sms_t *s, unsigned h, unsigned scroll, uint16_t *rgb, uint8_t *over)
{
    unsigned base = h == 192 ? (s->vr[2] & 14) << 10 : ((s->vr[2] & 12) << 10) | 0x700;
    unsigned c = s->gg ? 5 : 0, end = s->gg ? 26 : 32, last = 65536;
    const half_t *map = NULL;
    const word_t *tiles = NULL;
    int turned = 0;
    uint16_t *out = rgb + c * 8 + (scroll & 7);
    for (; c < end; c++, out += 8) {
        if (!map || c == 24) { /* the last columns may stand still */
            unsigned row = s->line + ((s->vr[0] & 128) && c >= 24 ? 0 : s->vr[9]);
            row %= h == 192 ? 224 : 256;
            map = (const half_t *)(s->vram + base + (row >> 3) * 64);
            tiles = (const word_t *)s->vram + (row & 7);
            turned = 7 - 2 * (int)(row & 7);
            last = 65536;
        }
        unsigned e = map[(c - (scroll >> 3)) & 31];
        if (e == last) {
            for (int i = 0; i < 8; i++)
                out[i] = out[i - 8];
            over[c] = over[c - 1];
            continue;
        }
        last = e;
        const word_t *tile = tiles + (e & 511) * 8;
        uint32_t planes = tile[e & DOWN ? turned : 0];
        const uint16_t *colour = s->palette + (e & UPPER ? 16 : 0);
        if (!planes) {
            unsigned v = colour[0];
            for (int i = 0; i < 8; i++)
                out[i] = (uint16_t)v;
            continue;
        }
        uint32_t row = row_of(planes);
        if (e & ACROSS) {
            out[7] = colour[row & 15];
            out[6] = colour[row >> 4 & 15];
            out[5] = colour[row >> 8 & 15];
            out[4] = colour[row >> 12 & 15];
            out[3] = colour[row >> 16 & 15];
            out[2] = colour[row >> 20 & 15];
            out[1] = colour[row >> 24 & 15];
            out[0] = colour[row >> 28];
        } else {
            out[0] = colour[row & 15];
            out[1] = colour[row >> 4 & 15];
            out[2] = colour[row >> 8 & 15];
            out[3] = colour[row >> 12 & 15];
            out[4] = colour[row >> 16 & 15];
            out[5] = colour[row >> 20 & 15];
            out[6] = colour[row >> 24 & 15];
            out[7] = colour[row >> 28];
        }
        if (e & PRIORITY) {
            unsigned solid = solid_of(planes);
            over[c] = (uint8_t)(e & ACROSS ? mirrored(solid) : solid);
        }
    }
}

/* Whether a sprite touches this line. The lines are marked once for each
 * change of the sprite table or of a register that has a say in it. */
static bool covered(sms_t *s, unsigned h)
{
    if (!s->marked) {
        const uint8_t *table = s->vram + ((s->vr[5] & 126) << 7);
        int size = (s->vr[1] & 2 ? 16 : 8) << (s->vr[1] & 1), i;
        memset(s->covered, 0, sizeof s->covered);
        for (i = 0; i < 64; i++) {
            int top = table[i] + 1;
            if (top == 209 && h == 192)
                break;
            if (top > 240)
                top -= 256;
            for (int y = top < 0 ? 0 : top; y < top + size && y < 256; y++)
                s->covered[y >> 5] |= 1u << (y & 31);
        }
        s->sprites = (uint8_t)i;
        s->marked = true;
    }
    return s->covered[s->line >> 5] >> (s->line & 31) & 1;
}

/* An earlier sprite wins even where the background hides it. fine is how far
 * the dots in over have moved to the right. rgb is NULL without a picture. */
static void objects(sms_t *s, uint16_t *rgb, const uint8_t *over, unsigned fine)
{
    uint8_t taken[36] = {0}; /* one bit a dot, with eight dots more on the left */
    const uint8_t *table = s->vram + ((s->vr[5] & 126) << 7);
    unsigned zoom = s->vr[1] & 1, tall = s->vr[1] & 2, lines = tall ? 16 : 8, count = 0;
    for (unsigned i = 0; i < s->sprites; i++) {
        unsigned top = table[i] + 1u;
        if (top > 240)
            top -= 256;
        unsigned row = (s->line - top) >> zoom;
        if (row >= lines)
            continue;
        if (++count > 8) {
            s->status |= 64;
            break;
        }
        const uint8_t *at = table + 128 + 2 * i;
        unsigned tile = at[1] | ((s->vr[6] & 4) << 6);
        if (tall)
            tile = (tile & ~1u) + (row >> 3);
        uint32_t planes = ((const word_t *)s->vram)[tile * 8 + (row & 7)];
        if (!planes)
            continue;
        int x = at[0] - (int)(s->vr[0] & 8);
        unsigned solid = solid_of(planes) << 8;
        if (zoom) { /* every dot twice */
            uint32_t twice = nibbles[solid >> 8] * 3;
            solid = 0;
            for (int j = 0; j < 8; j++, twice >>= 4)
                solid = solid << 2 | (twice & 3);
        }
        if (x < 0)
            solid &= 0xffffu >> -x;
        if (x > 240)
            solid &= 0xffffu << (x - 240) & 0xffff;
        unsigned from = (unsigned)(x + 8), shift = 8 - (from & 7);
        unsigned before = sixteen(taken, from);
        if (before & solid)
            s->status |= 32;
        uint8_t *bits = taken + (from >> 3);
        bits[0] |= (uint8_t)(solid << shift >> 16);
        bits[1] |= (uint8_t)(solid << shift >> 8);
        bits[2] |= (uint8_t)(solid << shift);
        if (!rgb)
            continue;
        solid &= ~before & ~sixteen(over, (unsigned)(x + 16) - fine);
        uint32_t dots = row_of(planes);
        for (unsigned j = 0; solid; j++, solid = solid << 1 & 0xffff)
            if (solid & 0x8000)
                rgb[x + (int)j] = s->palette[16 + (dots >> (4 * (j >> zoom)) & 15)];
    }
}

void sms_render(sms_t *s, sms_line_t out)
{
    unsigned h = height(s), y = s->line, r = s->vr[0];
    bool show = out && (!s->gg || (y >= 24 && y < 168)), on = (r & 4) && (s->vr[1] & 64);
    /* Without a picture only the two sprite flags are left to find. */
    bool sprites = on && covered(s, h) && (show || (s->status & 96) != 96);
    if (!show) {
        if (sprites)
            objects(s, NULL, NULL, 0);
        return;
    }
    _Alignas(uint32_t) uint16_t rgb[264]; /* the host may compare lines by words */
    uint16_t back = s->palette[16 + (s->vr[7] & 15)];
    unsigned w = s->gg ? 160 : 256, left = s->gg ? 48 : 0;
    unsigned start = left, end = left + w;
    if (on) {
        unsigned scroll = y < 16 && (r & 64) ? 0 : s->scroll;
        uint8_t over[2 + 32 + 4] = {0}; /* the first two stay empty */
        background(s, h, scroll, rgb, over + 2);
        for (unsigned i = 0; i < (scroll & 7); i++)
            rgb[i] = back;
        if (sprites)
            objects(s, rgb, over, scroll & 7);
        start = 0;
        end = r & 32 ? 8 : 0;
    }
    for (unsigned i = start; i < end; i++)
        rgb[i] = back;
    out(s->user, s->gg ? y - 24 : y, w, s->gg ? 144 : h, rgb + left);
}
