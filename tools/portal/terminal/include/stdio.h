#pragma once
#include <stddef.h>

int snprintf(char *dst, size_t size, const char *format, ...) __attribute__((format(printf, 3, 4)));
