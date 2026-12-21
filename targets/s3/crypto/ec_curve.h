/* The curve constants, shared by ec.c and ec_map.c only. */
#pragma once
#include "ec.h"

struct ec_curve {
    unsigned words;
    uint32_t factor_p, factor_n;
    uint32_t p[EC_WORDS], n[EC_WORDS], rr_p[EC_WORDS], rr_n[EC_WORDS], one[EC_WORDS];
    uint32_t b[EC_WORDS], gx[EC_WORDS], gy[EC_WORDS];
};
