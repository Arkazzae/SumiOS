/* One browser-to-worker handoff. The Store lock protects the slot and
 * its lifetime. Only the worker reads bytes while the slot is occupied. */
#pragma once

#include <string.h>
#include "system/store.h"

typedef struct {
    uint32_t token, total, next;
    size_t size;
    uint8_t bytes[STORE_USB_PIECE_MAX];
} store_upload_t;

static inline store_usb_result_t store_upload_put(store_upload_t *slot, uint32_t token,
                                                uint32_t offset, const void *data, size_t size)
{
    if (!token || token != slot->token || !data || !size || size > sizeof slot->bytes ||
        offset != slot->next || offset > slot->total || size > slot->total - offset)
        return STORE_USB_CONFLICT;
    if (slot->size)
        return STORE_USB_BUSY;
    memcpy(slot->bytes, data, size);
    slot->next += size;
    slot->size = size;
    return STORE_USB_OK;
}
