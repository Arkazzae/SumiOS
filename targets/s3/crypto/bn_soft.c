/* Montgomery multiplication, coarsely integrated operand scanning
 * (Koc, Acar and Kaliski, 1996). The result before the last step is
 * below 2m, so one masked subtraction finishes it. */
#include "bn.h"

void bn_mont(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m,
             uint32_t factor, unsigned n)
{
    uint32_t t[BN_MAX + 2];
    for (unsigned i = 0; i < n + 2; ++i)
        t[i] = 0;
    for (unsigned i = 0; i < n; ++i) {
        uint64_t c = 0;
        for (unsigned j = 0; j < n; ++j) {
            c += (uint64_t)a[j] * b[i] + t[j];
            t[j] = (uint32_t)c;
            c >>= 32;
        }
        c += t[n];
        t[n] = (uint32_t)c;
        t[n + 1] = (uint32_t)(c >> 32);
        uint32_t q = t[0] * factor;
        c = ((uint64_t)q * m[0] + t[0]) >> 32;
        for (unsigned j = 1; j < n; ++j) {
            c += (uint64_t)q * m[j] + t[j];
            t[j - 1] = (uint32_t)c;
            c >>= 32;
        }
        c += t[n];
        t[n - 1] = (uint32_t)c;
        t[n] = t[n + 1] + (uint32_t)(c >> 32);
    }
    /* t < 2m. Subtract m unless the top word is clear and t < m. */
    uint64_t borrow = 0;
    for (unsigned i = 0; i < n; ++i)
        borrow = ((uint64_t)t[i] - m[i] - borrow) >> 63;
    uint32_t mask = 0u - ((t[n] | (uint32_t)(borrow ^ 1)) & 1);
    borrow = 0;
    for (unsigned i = 0; i < n; ++i) {
        uint64_t d = (uint64_t)t[i] - (m[i] & mask) - borrow;
        r[i] = (uint32_t)d;
        borrow = d >> 63;
    }
    for (unsigned i = 0; i < n + 2; ++i)
        ((volatile uint32_t *)t)[i] = 0;
}
