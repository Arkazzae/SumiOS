#include "gate.h"
#include "../../update/official.h"
#include <string.h>

_Static_assert(sizeof ((s3_known_t *)0)->id == OFFICIAL_ID, "one length of ids");

static bool same(const uint8_t sha256[32], uint32_t size, const image_t *pin)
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

gate_t s3_gate(const uint8_t sha256[32], uint32_t size, const char *id, const s3_known_t *known,
               unsigned count, bool (*listed)(const uint8_t *, uint32_t, char *))
{
    /* All ids end within OFFICIAL_ID bytes: the table's and the list's by
     * their grammar, the header's by catalog_check. */
    gate_t found = GATE_FOREIGN;
    for (unsigned i = 0; i < count; ++i)
        if (same(sha256, size, &known[i].pin)) {
            if (!strncmp(known[i].id, id, OFFICIAL_ID))
                return GATE_OFFICIAL;
            found = GATE_OTHER_ID;
        }
    char named[OFFICIAL_ID] = {0};
    if (!listed || !listed(sha256, size, named))
        return found;
    return !strncmp(named, id, OFFICIAL_ID) ? GATE_OFFICIAL : GATE_OTHER_ID;
}

bool s3_known_named(const s3_known_t *known, unsigned count, const char *id, uint32_t size)
{
    for (unsigned i = 0; i < count; ++i)
        if (known[i].pin.size == size && !strncmp(known[i].id, id, OFFICIAL_ID))
            return true;
    return false;
}
