/* The board side of ble_system_t on the native port: the bond record in
 * the flash store and the hardware random source. Time comes from the
 * scheduler's millisecond clock, which the caller provides. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

size_t s3_ble_load(void *context, uint8_t *data, size_t capacity);
bool s3_ble_save(void *context, const uint8_t *data, size_t size);
bool s3_ble_random(void *context, uint8_t *out, unsigned size);
