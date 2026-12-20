#pragma once
#include "sumios/files.h"

enum { FAT_PART = 13, FAT_PARTS = 20, FAT_ALIAS_BYTES = 12 * 3 + 1 };
typedef struct {
    uint16_t text[FAT_PART * FAT_PARTS];
    uint8_t parts, left, sum;
} fat_name_t;

/* A long name belongs to the immediately following short entry only. */
uint8_t fat_checksum(const uint8_t alias[11]);
void fat_name_part(fat_name_t *name, const uint8_t entry[32]);
void fat_name_store(uint8_t entry[32], const fat_name_t *name, unsigned ordinal);
bool fat_short(uint8_t entry[32], const char *name);
bool fat_name_read(const fat_name_t *name, const uint8_t entry[32], char out[OS_NAME_MAX + 1]);
bool fat_alias(const uint8_t entry[32], char out[FAT_ALIAS_BYTES]);
bool fat_same(const char *name, const char *part, size_t length);
bool fat_component(const char *name, size_t length, fat_name_t *encoded);
