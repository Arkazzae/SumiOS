#pragma once
#include "volume.h"

bool file_busy(const item_t *item, bool exclusive);
bool directory_new(const char *path, item_t *out);
bool directory_replace(const item_t *item, uint32_t first, uint32_t size);
bool directory_publish_new(const char *path, uint32_t first, uint32_t size);
