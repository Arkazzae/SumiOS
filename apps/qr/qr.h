/* QR codes after ISO/IEC 18004, versions 1 to 12, error correction L and M. The whole text goes in
 * one segment: numeric or alphanumeric when every character allows it, bytes otherwise. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    QR_VERSION_MAX = 12,
    QR_SIZE_MAX = 17 + 4 * QR_VERSION_MAX,
    QR_CODEWORDS_MAX = 466, /* Of version 12. */
};

enum { QR_L, QR_M };

typedef struct {
    uint8_t modules[QR_SIZE_MAX * QR_SIZE_MAX]; /* Row by row. Bit 0 is dark, bit 1 a function. */
    uint8_t data[QR_CODEWORDS_MAX];             /* The bit stream, then the order in the symbol. */
    uint8_t codewords[QR_CODEWORDS_MAX];
    uint8_t version, size, level, mask;
} qr_t;

/* Bits the text needs in `version`. */
int qr_bits(const char *text, size_t length, int version);

/* Bits that fit in `version` at `level`. */
int qr_room(int version, int level);

/* False when the text does not fit. A mask from 0 to 7 is used as it is, -1 picks the one with the
 * lowest penalty. */
bool qr_encode(qr_t *q, const char *text, size_t length, int version, int level, int mask);

static inline bool qr_dark(const qr_t *q, int x, int y)
{
    return q->modules[y * q->size + x] & 1;
}
