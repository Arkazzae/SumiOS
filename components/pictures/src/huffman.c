#include "jpeg.h"

bool picture_codes_valid(const uint8_t counts[16], int *symbols)
{
    int free_codes = 1, n = 0;
    for (int i = 0; i < 16; i++) {
        n += counts[i];
        free_codes = 2 * free_codes - counts[i];
        if (free_codes < 0)
            return false;
    }
    *symbols = n;
    return n <= 256;
}

void picture_codes_make(codes_t *t, const uint8_t *raw)
{
    const uint8_t *s = raw + 16;
    unsigned at = 0;
    t->raw = raw;
    memset(t->fast, 0, sizeof t->fast);
    for (int length = 1; length <= 8; length++)
        for (int i = 0; i < raw[length - 1]; i++, s++)
            for (int k = 0; k < 256 >> length && at < 256; k++)
                t->fast[at++] = (uint16_t)(length << 8 | *s);
}

void picture_bits_start(bits_t *b, uint32_t at)
{
    pieces_seek(&b->in, at);
    b->bits = 0;
    b->left = b->made_up = 0;
    b->marker = 0;
    b->stopped = false;
}

void picture_bits_fill(picture_t *p, bits_t *b)
{
    const pieces_t *in = &b->in;
    while (b->left <= 24) {
        if (!b->stopped && in->next < in->count && in->data[in->next] != 0xFF) { /* Nearly always. */
            b->bits |= (uint32_t)in->data[b->in.next++] << (24 - b->left);
            b->left += 8;
            continue;
        }
        int c = b->stopped ? -1 : next_byte(p, &b->in);
        if (c == 0xFF) {
            int next = next_byte(p, &b->in);
            for (int i = 0; next == 0xFF && i < 512; i++) /* Fill bytes in front of a marker. */
                next = next_byte(p, &b->in);
            if (next) {
                b->marker = next < 0 ? 0 : (uint8_t)next;
                c = -1;
            }
        }
        if (c < 0) {
            b->stopped = true;
            b->made_up += 8;
            c = 0;
        }
        b->bits |= (uint32_t)c << (24 - b->left);
        b->left += 8;
    }
}

int picture_codes_long(bits_t *b, const uint8_t *raw)
{
    uint32_t code = 0, first = 0, index = 16;
    for (int n = 1; n <= 16; n++) {
        code |= b->bits >> (32 - n) & 1;
        uint32_t count = raw[n - 1];
        if (code < first + count) {
            bits_drop(b, n);
            return raw[index + code - first];
        }
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}
