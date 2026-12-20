#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The package reader and the file API use the same validated geometry.
 * root is the fixed FAT16 root LBA. FAT32 starts at root_cluster. */
typedef struct {
    uint32_t fat, root, data, clusters, root_cluster, fat_sectors, info;
    uint8_t span, copies;
    bool wide;
} fat_volume_t;

static inline unsigned fat_le16(const uint8_t *p)
{
    return p[0] | p[1] << 8;
}

static inline uint32_t fat_le32(const uint8_t *p)
{
    return fat_le16(p) | (uint32_t)fat_le16(p + 2) << 16;
}

static inline bool fat_valid(const fat_volume_t *v, uint32_t cluster)
{
    return cluster >= 2 && cluster - 2 < v->clusters &&
           cluster < (v->wide ? 0x0ffffff0u : 0xfff0u);
}

static inline uint32_t fat_entry(const fat_volume_t *v, const uint8_t *sector, uint32_t cluster)
{
    return v->wide ? fat_le32(sector + (cluster % 128) * 4) & 0x0fffffff :
                     fat_le16(sector + (cluster % 256) * 2);
}

static inline bool fat_last(const fat_volume_t *v, uint32_t link)
{
    return link >= (v->wide ? 0x0ffffff8u : 0xfff8u);
}

/* A single bounded directory walk and one candidate file, no sector
 * cache. On FAT_READ supply sector lba to fat_feed. FAT_MATCH means that
 * *size* bytes have been copied. The caller still has to verify them. */
enum fat_result { FAT_INVALID = -1, FAT_READ, FAT_EMPTY, FAT_MATCH, FAT_REJECTED };
/* Start at LBA 0 with the card's sector count. FAT_READ requests the
 * boot sector inside a partition. FAT_MATCH publishes the layout. */
enum fat_result fat_mount(fat_volume_t *v, uint32_t *lba, uint64_t *sectors, const uint8_t sector[512]);
typedef bool (*fat_sink_t)(void *context, const uint8_t *bytes, unsigned size);
typedef struct {
    uint32_t lba, copied;
    uint64_t sectors;
    fat_volume_t volume;
    uint32_t cluster, position;
    uint32_t dir_lba, dir_cluster, dir_position, slot, visits;
    uint8_t phase;
    bool apps, file;
    uint8_t *out;
    uint32_t size;
    const char *name;
    fat_sink_t sink;
    void *context;
} fat_t;
void fat_begin(fat_t *f, uint64_t sectors, uint8_t *out, uint32_t size);
/* One short name at the root. The sink receives at most limit bytes, in
 * order. A successful sink still needs FAT_MATCH before committing. */
void fat_stream(fat_t *f, uint64_t sectors, const char name[11], uint32_t limit,
                fat_sink_t sink, void *context);
enum fat_result fat_feed(fat_t *f, const uint8_t sector[512]);
void fat_more(fat_t *f);
