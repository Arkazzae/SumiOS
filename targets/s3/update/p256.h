#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Public verification only. SEC 1 uncompressed point, SHA-256, big-endian r || s. */
bool s3_verify_p256(const uint8_t public_key[65], const uint8_t digest[32],
                    const uint8_t signature[64]);
bool s3_signed(unsigned key, const uint8_t digest[32], const uint8_t signature[64]);
uint32_t s3_key_mask(void);
