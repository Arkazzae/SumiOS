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
        uint32_t c = 0, top = 0;
        for (unsigned j = 0; j < n; ++j)
            t[j] = bn_mac(a[j], b[i], t[j], &c);
        t[n] = bn_adc(t[n], c, &top);
        t[n + 1] = top;
        uint32_t q = t[0] * factor;
        c = 0;
        (void)bn_mac(q, m[0], t[0], &c);
        for (unsigned j = 1; j < n; ++j)
            t[j - 1] = bn_mac(q, m[j], t[j], &c);
        top = 0;
        t[n - 1] = bn_adc(t[n], c, &top);
        t[n] = t[n + 1] + top;
    }
    /* t < 2m. Subtract m unless the top word is clear and t < m. */
    uint32_t mask = (0u - (t[n] & 1)) | ~bn_less(t, m, n), borrow = 0;
    for (unsigned i = 0; i < n; ++i)
        r[i] = bn_sbb(t[i], m[i] & mask, &borrow);
    for (unsigned i = 0; i < n + 2; ++i)
        ((volatile uint32_t *)t)[i] = 0;
}
