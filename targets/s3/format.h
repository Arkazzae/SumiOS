#pragma once
#include <stdarg.h>
#include <stddef.h>

/* Formatting subset required by the pinned packages. */
int s3_snprintf(char *out, size_t capacity, const char *format, ...);
int s3_vsnprintf(char *out, size_t capacity, const char *format, va_list args);
