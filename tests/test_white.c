/* gfx_white in C against a model of white_s3.S. The model runs the same instructions in the same
 * order, each one written out from the ESP32-S3 manual, so what passes here is what the assembly
 * computes if it was copied right. */
#include <string.h>

#include "../components/gfx/src/white.h"
#include "gfx/color.h"
#include "gfx/surface.h"
#include "test.h"

enum { ROW = GFX_STRIDE_WHITE4(GFX_W), COLUMN = GFX_ROWS * 2, LAYER = ROW * GFX_H };

/* The vector unit. Registers are 16 bytes, lowest first, as in memory. */
typedef struct {
    uint8_t b[16];
} q_t;

static q_t q[8];
static unsigned sar;

static uint16_t lane16(const q_t *r, int i)
{
    return (uint16_t)(r->b[2 * i] | r->b[2 * i + 1] << 8);
}

static uint32_t l32i(uintptr_t address)
{
    uint32_t v;
    memcpy(&v, (const void *)(address & ~(uintptr_t)3), 4);
    return v;
}

static void movi_32_q(q_t *r, uint32_t a, int sel)
{
    memcpy(r->b + 4 * sel, &a, 4);
}

static void zero_q(q_t *r)
{
    memset(r, 0, sizeof *r);
}

static void vldbc_16(q_t *r, uintptr_t address)
{
    uint16_t v;
    memcpy(&v, (const void *)(address & ~(uintptr_t)1), 2);
    for (int i = 0; i < 8; i++)
        memcpy(r->b + 2 * i, &v, 2);
}

/* Lanes of `size` bytes: zip interleaves the lanes of both registers, unzip undoes it. */
static void vzip(q_t *a, q_t *b, int size)
{
    uint8_t z[32];
    for (int i = 0; i < 16 / size; i++) {
        memcpy(z + 2 * i * size, a->b + i * size, size);
        memcpy(z + (2 * i + 1) * size, b->b + i * size, size);
    }
    memcpy(a->b, z, 16);
    memcpy(b->b, z + 16, 16);
}

static void vunzip(q_t *a, q_t *b, int size)
{
    uint8_t c[32];
    memcpy(c, a->b, 16);
    memcpy(c + 16, b->b, 16);
    for (int i = 0; i < 16 / size; i++) {
        memcpy(a->b + i * size, c + 2 * i * size, size);
        memcpy(b->b + i * size, c + (2 * i + 1) * size, size);
    }
}

static void ldxq_32(q_t *to, const q_t *in, uintptr_t base, int sel4, int sel8)
{
    movi_32_q(to, l32i(base + lane16(in, sel8) * 4u), sel4);
}

static void vld_128_ip(q_t *r, uintptr_t *address, int step)
{
    memcpy(r->b, (const void *)(*address & ~(uintptr_t)15), 16);
    *address += (uintptr_t)(intptr_t)step;
}

static void vst_128_ip(const q_t *r, uintptr_t *address, int step)
{
    memcpy((void *)(*address & ~(uintptr_t)15), r->b, 16);
    *address += (uintptr_t)(intptr_t)step;
}

static void notq(q_t *to, const q_t *a)
{
    for (int i = 0; i < 16; i++)
        to->b[i] = (uint8_t)~a->b[i];
}

static void andq(q_t *to, const q_t *a, const q_t *b)
{
    for (int i = 0; i < 16; i++)
        to->b[i] = a->b[i] & b->b[i];
}

static void xorq(q_t *to, const q_t *a, const q_t *b)
{
    for (int i = 0; i < 16; i++)
        to->b[i] = a->b[i] ^ b->b[i];
}

static void vmul_u16(q_t *to, const q_t *a, const q_t *b)
{
    for (int i = 0; i < 8; i++) {
        uint32_t v = (uint32_t)lane16(a, i) * lane16(b, i) >> (sar & 63);
        to->b[2 * i] = (uint8_t)v;
        to->b[2 * i + 1] = (uint8_t)(v >> 8);
    }
}

/* The data of white_s3.S: k of two pixels per entry, a word of zeros, the mask. */
static struct {
    uint32_t weights[257];
    uint16_t mask;
} data;

static void make_data(void)
{
    for (unsigned b = 0; b < 256; b++)
        data.weights[b] = (64 - gfx_white_weight(b & 15)) | (64 - gfx_white_weight(b >> 4)) << 16;
    data.weights[256] = 0;
    data.mask = 0xf81f;
}

/* white_s3.S, line by line, with the same names. */
#define in0  (&q[0])
#define in1  (&q[2])
#define in2  (&q[1])
#define in3  (&q[0])
#define mask (&q[3])
#define low  (&q[4])
#define high (&q[5])
#define p    (&q[6])
#define s    (&q[7])

static uintptr_t table, load, store;

static void split(void)
{
    notq(p, p);
    andq(s, p, mask);
    xorq(p, p, s);
}

static void scale(const q_t *k)
{
    vmul_u16(s, s, k);
    vmul_u16(p, p, k);
}

static void weight(q_t *to, const q_t *in, int lane, int index)
{
    ldxq_32(to, in, table, lane, index);
}

static void pair(const q_t *in)
{
    vld_128_ip(p, &load, COLUMN);
    vunzip(low, high, 2);
    split();
    scale(low);
    weight(low, in, 0, 0);
    xorq(s, s, p);
    weight(low, in, 1, 1);
    andq(s, s, mask);
    xorq(s, s, p);
    weight(low, in, 2, 2);
    notq(s, s);
    vst_128_ip(s, &store, COLUMN);
    vld_128_ip(p, &load, COLUMN);
    weight(low, in, 3, 3);
    split();
    scale(high);
    weight(high, in, 0, 4);
    xorq(s, s, p);
    weight(high, in, 1, 5);
    andq(s, s, mask);
    xorq(s, s, p);
    weight(high, in, 2, 6);
    notq(s, s);
    weight(high, in, 3, 7);
    vst_128_ip(s, &store, COLUMN);
}

static void model(const uint8_t *layer, int x, int n, uint16_t *columns)
{
    uintptr_t w = (uintptr_t)layer, out = (uintptr_t)columns, t;
    uint32_t blocks, left, r0, r1, r2, r3, r4, r5, r6, r7;
    uintptr_t a15;
    w += (unsigned)x >> 1;
    blocks = (unsigned)n >> 3;
    if (!blocks)
        return;
    sar = 6;
    table = (uintptr_t)&data;
    t = table + 1024 + 4;
    vldbc_16(mask, t);
columns:
    left = 17;
rows:
    t = table + 1024;
    left--;
    a15 = w + 7 * ROW;
    if (!left)
        a15 = t;
    r0 = l32i(w);
    r1 = l32i(w + ROW);
    r2 = l32i(w + 2 * ROW);
    r3 = l32i(w + 3 * ROW);
    r4 = l32i(w + 4 * ROW);
    r5 = l32i(w + 5 * ROW);
    r6 = l32i(w + 6 * ROW);
    r7 = l32i(a15);
    if (r0 | r1 | r2 | r3 | r4 | r5 | r6 | r7)
        goto white;
    w += 8 * ROW;
    out += 16;
    if (left)
        goto rows;
next:
    w = w - 17 * 8 * ROW + 4;
    out = out + 8 * COLUMN - 17 * 16;
    if (--blocks)
        goto columns;
    return;

white:
    movi_32_q(in0, r0, 0);
    movi_32_q(in0, r1, 1);
    movi_32_q(in0, r2, 2);
    movi_32_q(in0, r3, 3);
    movi_32_q(in2, r4, 0);
    movi_32_q(in2, r5, 1);
    movi_32_q(in2, r6, 2);
    movi_32_q(in2, r7, 3);
    vunzip(in0, in2, 1);
    vunzip(in0, in2, 1);
    zero_q(in1);
    vzip(in0, in1, 1);
    weight(low, in0, 0, 0);
    weight(low, in0, 1, 1);
    weight(low, in0, 2, 2);
    weight(low, in0, 3, 3);
    weight(high, in0, 0, 4);
    weight(high, in0, 1, 5);
    weight(high, in0, 2, 6);
    weight(high, in0, 3, 7);
    zero_q(in3);
    vzip(in2, in3, 1);
    load = out;
    store = out;
    pair(in1);
    pair(in2);
    pair(in3);
    vld_128_ip(p, &load, COLUMN);
    vunzip(low, high, 2);
    split();
    scale(low);
    w += 8 * ROW;
    xorq(s, s, p);
    andq(s, s, mask);
    xorq(s, s, p);
    notq(s, s);
    vst_128_ip(s, &store, COLUMN);
    vld_128_ip(p, &load, COLUMN);
    split();
    scale(high);
    out += 16;
    xorq(s, s, p);
    andq(s, s, mask);
    xorq(s, s, p);
    notq(s, s);
    vst_128_ip(s, &store, COLUMN);
    if (left)
        goto rows;
    goto next;
}

#undef in0
#undef in1
#undef in2
#undef in3
#undef mask
#undef low
#undef high
#undef p
#undef s

static _Alignas(16) uint16_t want[16 * GFX_ROWS + 8], got[16 * GFX_ROWS + 8];

static unsigned rnd(void)
{
    static uint32_t state = 12345;
    state = state * 1664525u + 1013904223u;
    return state >> 8;
}

/* Every level of white over every pixel. The pixels fill rows 0 to 134 of 16 columns, the levels
 * run diagonally and move by one each time, so each pixel gets every level in turn and the levels
 * reach every lane and every row of a block. */
static void every_level_over_every_pixel(uint8_t *layer)
{
    static uint16_t seen[65536];
    for (unsigned base = 0; base < 65536; base += 16 * GFX_H) {
        int x = 8 * (int)(base / (16 * GFX_H) % 29);
        for (unsigned shift = 0; shift < 16; shift++) {
            for (int y = 0; y < GFX_H; y++)
                for (int i = 0; i < ROW; i++)
                    layer[y * ROW + i] = (uint8_t)(((2 * i + y + shift) & 15) |
                                                   ((2 * i + 1 + y + shift) << 4 & 0xf0));
            for (int c = 0; c < 16; c++) {
                for (int y = 0; y < GFX_H; y++)
                    want[c * GFX_ROWS + y] = (uint16_t)(base + c * GFX_H + y);
                want[c * GFX_ROWS + GFX_H] = 0x5a5a;
            }
            memcpy(got, want, sizeof want);
            gfx_white(layer, x, 16, want);
            model(layer, x, 16, got);
            CHECK(!memcmp(got, want, sizeof want));
            for (int c = 0; c < 16; c++) {
                for (int y = 0; y < GFX_H; y++) {
                    uint16_t pixel = (uint16_t)(base + c * GFX_H + y);
                    unsigned level = (unsigned)(x + c + y + (int)shift) & 15;
                    CHECK_EQ(want[c * GFX_ROWS + y], gfx_white565(pixel, level));
                    seen[pixel] |= (uint16_t)(1u << level);
                }
                CHECK_EQ(want[c * GFX_ROWS + GFX_H], 0x5a5a);
            }
        }
    }
    for (int i = 0; i < 65536; i++)
        CHECK_EQ(seen[i], 0xffff);
}

/* Layers from empty to full, at every place, over pixels of which a quarter are black. */
static void random_layers_at_every_place(uint8_t *layer)
{
    for (int k = 0; k < 24; k++) {
        for (int i = 0; i < LAYER; i += 4) {
            uint32_t v = rnd() | rnd() << 24, kind = rnd() % 8;
            v = kind < (unsigned)k % 8 ? 0 : kind == 7 ? 0xffffffff : v;
            memcpy(layer + i, &v, 4);
        }
        for (int x = 0; x < GFX_W; x += 8) {
            for (int n = 0; n <= 16 && x + n <= GFX_W; n += 8) {
                for (size_t i = 0; i < sizeof want / 2; i++)
                    want[i] = rnd() % 4 ? (uint16_t)rnd() : 0;
                memcpy(got, want, sizeof want);
                gfx_white(layer, x, n, want);
                model(layer, x, n, got);
                CHECK(!memcmp(got, want, sizeof want));
            }
        }
    }
}

int main(void)
{
    /* Exactly the size of a layer, so that reading past its last row is caught. */
    uint8_t *layer = malloc(LAYER);
    CHECK(layer != NULL);
    if (!layer)
        TEST_END();
    make_data();
    every_level_over_every_pixel(layer);
    random_layers_at_every_place(layer);
    free(layer);
    TEST_END();
}
