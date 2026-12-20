/* Single public key table for both update formats. */
#include "p256.h"
#include "update/keys.h"
#include "update/update.h"

bool s3_signed(unsigned key, const uint8_t digest[32], const uint8_t signature[64])
{
    return key < sizeof KEYS / sizeof *KEYS && KEYS[key][0] == 4 &&
           s3_verify_p256(KEYS[key], digest, signature);
}

uint32_t s3_key_mask(void)
{
    uint32_t mask = 0;
    _Static_assert(sizeof KEYS / sizeof *KEYS <= UPDATE_KEYS, "update key slots");
    for (unsigned i = 0; i < sizeof KEYS / sizeof *KEYS; ++i)
        if (KEYS[i][0] == 4)
            mask |= 1u << i;
    return mask;
}
