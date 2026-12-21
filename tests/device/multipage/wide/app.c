/* A test package of four pages: 240 KiB of constants, then the code. */
#include "../table.h"

#define WORDS WIDE_WORDS
static const uint32_t table[WORDS] = {
    T4096(0) T4096(1) T4096(2) T4096(3) T4096(4) T4096(5) T4096(6) T4096(7)
    T4096(8) T4096(9) T4096(10) T4096(11) T4096(12) T4096(13) T4096(14)
};
#include "../body.h"

const os_app_t app_wide = {SUMIOS_API, sizeof(fixture_t), open, close, key, draw};
