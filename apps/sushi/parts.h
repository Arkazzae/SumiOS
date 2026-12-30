/* What the files behind ops.h share. */
#pragma once
#include "ops.h"

uint32_t op_crc32(uint32_t crc, const uint8_t *data, size_t n); /* Starts with 0. */
/* 64 small hex digits. The key has at most 64 bytes, the block of SHA-256. */
void op_hmac(const uint8_t *key, size_t length, const uint8_t *data, size_t n, char out[129]);
/* gzip or zlib, whole and with a right sum at the end. Returns as op_run does. */
int op_gunzip(const uint8_t *in, size_t n, uint8_t *out, size_t cap, int *bad);
