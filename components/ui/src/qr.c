/* One size of QR code, for an address on the screen: ISO/IEC 18004, version 1, error correction L,
 * alphanumeric, mask 0. The QR app has the other sizes. */
#include <string.h>

#include "ui/setup.h"

enum { DATA = 19, CHECK = 7, MOST = DATA + CHECK };

static void put(uint8_t *bytes, int *at, unsigned value, int bits)
{
    for (; bits--; ++*at)
        bytes[*at / 8] |= (uint8_t)((value >> bits & 1) << (7 - *at % 8));
}

/* Times x in GF(256) with 0x11d. */
static uint8_t twice(uint8_t v)
{
    return (uint8_t)(v << 1 ^ (v >> 7) * 0x1d);
}

static uint8_t times(uint8_t a, uint8_t b)
{
    uint8_t r = 0;
    for (; b; b >>= 1, a = twice(a))
        r ^= b & 1 ? a : 0;
    return r;
}

/* What the finders, their edges, the timing and the format take. */
static bool taken(int x, int y)
{
    return (y < 9 && (x < 9 || x > UI_QR - 9)) || (x < 9 && y > UI_QR - 9) || x == 6 || y == 6;
}

static void finder(uint32_t rows[UI_QR], int left, int top)
{
    static const uint8_t ring[7] = {0x7f, 0x41, 0x5d, 0x5d, 0x5d, 0x41, 0x7f};
    for (int y = 0; y < 7; y++)
        rows[top + y] |= (uint32_t)ring[y] << left;
}

bool ui_qr(uint32_t rows[UI_QR], const char *text)
{
    static const char set[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
    /* The generator of seven codewords, without its leading 1. */
    static const uint8_t generator[CHECK] = {127, 122, 154, 164, 11, 68, 117};
    uint8_t bytes[MOST] = {0};
    const size_t length = strlen(text);
    int at = 0;
    if (length > UI_QR_TEXT)
        return false;
    put(bytes, &at, 2, 4);
    put(bytes, &at, (unsigned)length, 9);
    for (size_t i = 0; i < length; i += 2) {
        const char *a = strchr(set, text[i]), *b = i + 1 < length ? strchr(set, text[i + 1]) : NULL;
        if (!a || (i + 1 < length && !b))
            return false;
        put(bytes, &at, b ? (unsigned)((a - set) * 45 + (b - set)) : (unsigned)(a - set), b ? 11 : 6);
    }
    /* Up to four zeros end it, then whole bytes that alternate. */
    at = at + 4 < DATA * 8 ? at + 4 : DATA * 8;
    for (int i = (at + 7) / 8, pad = 0xec; i < DATA; i++, pad ^= 0xec ^ 0x11)
        bytes[i] = (uint8_t)pad;
    uint8_t *check = bytes + DATA;
    for (int i = 0; i < DATA; i++) {
        uint8_t lead = bytes[i] ^ check[0];
        for (int k = 0; k < CHECK; k++)
            check[k] = (k + 1 < CHECK ? check[k + 1] : 0) ^ times(generator[k], lead);
    }

    memset(rows, 0, UI_QR * sizeof *rows);
    finder(rows, 0, 0);
    finder(rows, UI_QR - 7, 0);
    finder(rows, 0, UI_QR - 7);
    for (int i = 8; i < UI_QR - 8; i += 2) {
        rows[6] |= 1u << i;
        rows[i] |= 1u << 6;
    }
    /* Level L with mask 0, and the module that is always dark. */
    static const unsigned format = 0x77c4;
    for (int i = 0; i < 15; i++) {
        unsigned bit = format >> i & 1;
        rows[i < 6 ? i : i < 8 ? i + 1 : UI_QR - 15 + i] |= bit << 8;
        rows[8] |= bit << (i < 8 ? UI_QR - 1 - i : i == 8 ? 7 : 14 - i);
    }
    rows[UI_QR - 8] |= 1u << 8;

    /* In pairs of columns from the right, up and down in turns. Column 6 is the timing's. */
    int bit = 0;
    for (int pair = 0; pair < UI_QR / 2; pair++) {
        int right = UI_QR - 1 - 2 * pair;
        right -= right <= 6;
        for (int step = 0; step < UI_QR; step++) {
            int y = pair % 2 ? step : UI_QR - 1 - step;
            for (int x = right; x > right - 2; x--) {
                if (taken(x, y))
                    continue;
                unsigned dark = bytes[bit / 8] >> (7 - bit % 8) & 1;
                bit++;
                rows[y] |= (uint32_t)(dark ^ !((x + y) & 1)) << x;
            }
        }
    }
    return true;
}
