#pragma once
#include <stddef.h>

/* Formatting subset required by the pinned packages. */
int s3_snprintf(char *out, size_t capacity, const char *format, ...);
