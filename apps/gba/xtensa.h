/* Host-only decoder of the instructions emitted by jit.c. The address
 * registers are modelled separately and cannot be used for arithmetic. */
#pragma once
#include <stdlib.h>
#include <string.h>
#if defined(GBA_JIT_MODEL)
static unsigned jit_calls;
void gba_jit_model(const uint8_t *, gba_cpu_t *, uint8_t *const *);
void gba_jit_model(const uint8_t *code, gba_cpu_t *cpu, uint8_t *const *mem)
{
    unsigned sar = 0;
    uint32_t r[16] = {0};
    uint8_t *pointer = NULL;
    if (rd16(code) != 0x4136 || code[2])
        abort();
    jit_calls++;
    for (unsigned pc = 3; pc < 480; pc += 3) {
        const uint8_t *p = code + pc;
        if (rd16(p) == 0xf01d)
            return;
        unsigned op = rd16(p) | p[2] << 16;
        unsigned t = op >> 4 & 15, s = op >> 8 & 15, d = op >> 12 & 15, n = op >> 16;
        if ((op & 15) == 2) {
            if (t < 4)
                abort();
            if (d == 10)
                r[t] = sign_ext(s << 8 | n, 12);
            else if (d == 12)
                r[t] = r[s] + (int8_t)n;
            else if (s == 2 && (d == 2 || d == 6) && n < 20 && n != 15) {
                uint8_t *field = (uint8_t *)cpu + n * 4;
                if (d == 2)
                    r[t] = rd32(field);
                else
                    wr32(field, r[t]);
            } else if (s == 3 && d == 2 && t == 4 && n < 6)
                pointer = mem[n];
            else if (s == 4 && pointer && !n && (d & 3) != 3 && d < 7) {
                unsigned size = 1u << (d & 3);
                if (d & 4)
                    memcpy(pointer, &r[t], size);
                else {
                    r[t] = 0;
                    memcpy(&r[t], pointer, size);
                }
                pointer = NULL;
            } else
                abort();
        } else if (!(op & 15) && d >= 4) {
            uint32_t x = r[s], y = r[t];
            switch (n) {
            case 0x10: r[d] = x & y; break;
            case 0x20: r[d] = x | y; break;
            case 0x30: r[d] = x ^ y; break;
            case 0x80: r[d] = x + y; break;
            case 0xc0: r[d] = x - y; break;
            case 0x82: r[d] = x * y; break;
            case 0x62: r[d] = x < y; break;
            case 0x60: r[d] = 0u - y; break;
            case 0x01:
            case 0x11: r[d] = x << ((32 - (t | (n & 16))) & 31); break;
            case 0x40: sar = s | (t & 1) << 4; break;
            case 0x81:
                if (s != t)
                    abort();
                r[d] = rotate(y, sar);
                break;
            case 0x41: r[d] = y >> s; break;
            case 0x21:
            case 0x31: r[d] = (uint32_t)((int32_t)y >> (s | (n & 16))); break;
            default:
                if ((n & 14) != 4)
                    abort();
                r[d] = y >> (s | (n & 1) << 4) & ((2u << (n >> 4)) - 1);
            }
        } else
            abort();
    }
    abort();
}
#endif
