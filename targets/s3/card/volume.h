#pragma once
#include "fat.h"
#include "names.h"

/* Cluster zero denotes only the fixed FAT16 root or an empty file. */
typedef struct {
    uint32_t first, current, index, anchor;
} chain_t;

typedef struct {
    chain_t chain;
    uint32_t slot;
    bool ended;
} directory_t;

typedef struct {
    os_entry_t entry;
    char alias[FAT_ALIAS_BYTES];
    uint8_t raw[32];
    uint32_t first, parent, slot;
    uint8_t parts, attributes;
} item_t;

extern fat_volume_t volume;
extern uint32_t volume_generation;
extern os_error_t file_error;
/* Set only around the system's own synchronous calls (svc/accounts.c):
 * paths then reach /chat.txt and /accounts instead of every other path,
 * which app file calls never see. */
extern bool volume_private;
bool file_fail(os_error_t error);
bool volume_ready(void);
void volume_release(void);
bool volume_sync(void);
bool volume_live(void);
const uint8_t *volume_read(uint32_t lba);
void volume_wipe(void); /* Forgets the sector that was read last. */
bool volume_sector(chain_t *chain, uint32_t index, uint32_t *lba);
bool volume_lookup(const char *path, item_t *out);
bool volume_next(directory_t *dir, item_t *out);
bool volume_child(uint32_t parent, const char *part, size_t length, item_t *out);
bool volume_parent(const char *path, uint32_t avoid, uint32_t *parent, const char **leaf);
uint8_t *volume_edit(uint32_t lba);
bool volume_commit(uint32_t lba, const uint8_t bytes[512]);
/* Sectors of files that follow each other, up to SD_RUN. */
bool volume_commit_run(uint32_t lba, const uint8_t *bytes, unsigned count);
bool volume_grow(chain_t *chain, bool directory);
bool volume_check(uint32_t first, uint32_t parent, uint32_t size);
bool volume_free(uint32_t first);
/* Another entry may name this item's chain. */
bool volume_shared(const item_t *item);
/* In byte 12 of an entry, whose bits 3 and 4 are the letter case and the
 * others reserved: the file was on its way to another folder and may have
 * a name in each. */
enum { ENTRY_MOVING = 0x80 };

static inline void fat_put(uint8_t *p, uint32_t value, unsigned bytes)
{
    while (bytes--) {
        *p++ = value;
        value >>= 8;
    }
}
