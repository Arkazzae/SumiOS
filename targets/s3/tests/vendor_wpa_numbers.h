/* One operation of vendor/wpa/ec.c on operands from the test, which has Python
 * integers to compare with. Returns the octets in `out`, or -1 for an error. */
#pragma once
#include <stddef.h>
#include <stdint.h>

int numbers(unsigned what, const uint8_t *in, size_t size, uint8_t out[128]);
