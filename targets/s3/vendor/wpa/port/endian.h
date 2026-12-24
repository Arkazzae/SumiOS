/* newlib and macOS have only machine/endian.h, Linux only endian.h. */
#pragma once
#if __has_include_next(<endian.h>)
#include_next <endian.h>
#else
#include <machine/endian.h>
#endif
