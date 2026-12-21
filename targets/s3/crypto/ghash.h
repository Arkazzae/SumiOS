/* GHASH, NIST SP 800-38D section 6.4, shared by TLS and the Passwords vault. */
#pragma once
#include <stdint.h>

/* y = (y xor block) * h in GF(2^128), as big-endian words. Constant time. */
void s3_ghash(uint32_t y[4], const uint32_t h[4], const uint8_t block[16]);
