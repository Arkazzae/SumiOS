/* Several pixels at once. The SDK turns memcpy into a real call even for four bytes, so loops read and
 * write words through this type instead. The address has to be a multiple of 4. */
#pragma once

#include <stdint.h>

typedef uint32_t __attribute__((may_alias)) gfx_word_t;
