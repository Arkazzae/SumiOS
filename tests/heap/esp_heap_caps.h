#pragma once

#include <stddef.h>
#include <stdint.h>

enum { MALLOC_CAP_INTERNAL = 1, MALLOC_CAP_8BIT = 2 };

size_t heap_caps_get_largest_free_block(uint32_t caps);
void *heap_caps_malloc(size_t size, uint32_t caps);
void *heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps);
void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps);
void heap_caps_free(void *ptr);
