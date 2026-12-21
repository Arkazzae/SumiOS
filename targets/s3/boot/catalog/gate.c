#include "gate.h"
#include "../../update/official.h"
#include <string.h>

static bool pinned(const uint8_t sha256[32], uint32_t size, const image_t *pin)
{
    if (pin->size != size)
        return false;
    for (unsigned i = 0; i < 8; ++i) {
        const uint8_t *b = sha256 + 4 * i;
        uint32_t word = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
        if (word != pin->digest[i])
            return false;
    }
    return true;
}

gate_t s3_gate(const uint8_t sha256[32], uint32_t size, const char *id, const image_t *pins,
               unsigned count, bool (*listed)(const uint8_t *, uint32_t, char *))
{
    for (unsigned i = 0; i < count; ++i)
        if (pinned(sha256, size, &pins[i]))
            return GATE_PINNED;
    char named[OFFICIAL_ID] = {0};
    if (!listed || !listed(sha256, size, named))
        return GATE_FOREIGN;
    /* Both end within OFFICIAL_ID bytes: the list's by its grammar, the
     * header's by catalog_check. */
    return !strncmp(named, id, OFFICIAL_ID) ? GATE_OFFICIAL : GATE_OTHER_ID;
}
