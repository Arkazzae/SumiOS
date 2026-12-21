/* A test package of one page, mapped between launches of the wide one. */
#include "../table.h"

#define WORDS NARROW_WORDS
static const uint32_t table[WORDS] = {T256(0) T256(1) T256(2) T256(3)};
#include "../body.h"

const os_app_t app_narrow = {SUMIOS_API, sizeof(fixture_t), open, close, key, draw};
