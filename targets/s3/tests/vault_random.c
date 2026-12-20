/* Only the diagnostic tour uses a repeatable salt and IVs. */
#include "../vault.h"

bool vault_random(uint8_t *out, size_t size)
{
    static uint8_t next;
    for (size_t i = 0; i < size; ++i)
        out[i] = next++;
    return true;
}
