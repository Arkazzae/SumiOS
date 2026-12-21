/* The identity and the bonds live in one system value of the native
 * store, at most 374 octets of its 1024-octet limit. */
#include "native.h"
#include "../store.h"
#include "../vault.h"

#define RECORD "bluetooth"

size_t s3_ble_load(void *context, uint8_t *data, size_t capacity)
{
    (void)context;
    return s3_app_load(S3_SYSTEM_ID, RECORD, data, capacity);
}

bool s3_ble_save(void *context, const uint8_t *data, size_t size)
{
    (void)context;
    return s3_app_save(S3_SYSTEM_ID, RECORD, data, size);
}

bool s3_ble_random(void *context, uint8_t *out, unsigned size)
{
    (void)context;
    return vault_random(out, size);
}
