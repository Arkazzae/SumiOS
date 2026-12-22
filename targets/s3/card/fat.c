/* Read .app files in /apps by short directory entries. A long name has an
 * ordinary alias with the same APP extension. No file names are executed. */
#include "fat.h"
#include <string.h>

enum { FIRST, CONTENT, LINK, DONE, MAX_DIR_SECTORS = 256 };

static enum fat_result follow(fat_t *f, uint32_t cluster)
{
    if (!fat_valid(&f->volume, cluster))
        return FAT_INVALID;
    f->cluster = cluster;
    f->lba = f->volume.data + (cluster - 2) * f->volume.span;
    f->phase = CONTENT;
    f->position = 0;
    return FAT_READ;
}

static enum fat_result boot(fat_volume_t *v, uint32_t lba, uint64_t sectors, const uint8_t *b)
{
    unsigned span = b[13], reserved = fat_le16(b + 14), copies = b[16], entries = fat_le16(b + 17);
    unsigned root = entries / 16;
    uint32_t total = fat_le16(b + 19), length = fat_le16(b + 22);
    if (!total)
        total = fat_le32(b + 32);
    if (!length)
        length = fat_le32(b + 36);
    uint64_t overhead = reserved + (uint64_t)length * copies + root;
    if (fat_le16(b + 510) != 0xaa55 || fat_le16(b + 11) != 512 ||
        !span || span > 128 || (span & (span - 1)) || !reserved ||
        !copies || copies > 2 || !length || entries % 16 ||
        total > sectors || overhead >= total)
        return FAT_INVALID;
    uint32_t clusters = (total - overhead) / span;
    v->wide = clusters >= 65525;
    if (clusters < 4085 || clusters > 0x0ffffff5 ||
        (uint64_t)length * (v->wide ? 128 : 256) < clusters + 2 ||
        (v->wide ? entries || fat_le16(b + 22) || fat_le16(b + 42) : !entries || !fat_le16(b + 22)))
        return FAT_INVALID;
    v->fat_sectors = length;
    v->copies = copies;
    v->span = span;
    v->clusters = clusters;
    v->fat = lba + reserved;
    v->data = lba + overhead;
    if (v->wide) {
        unsigned flags = fat_le16(b + 40);
        if (flags & 128) {
            unsigned active = flags & 15;
            if (active >= copies)
                return FAT_INVALID;
            v->fat += active * length;
            v->copies = 1;
        }
        v->root_cluster = fat_le32(b + 44);
        if (!fat_valid(v, v->root_cluster))
            return FAT_INVALID;
        unsigned info = fat_le16(b + 48);
        if (info && info < reserved)
            v->info = lba + info;
    } else {
        v->root = v->data - root;
    }
    return FAT_MATCH;
}

enum fat_result fat_mount(fat_volume_t *v, uint32_t *lba, uint64_t *sectors, const uint8_t b[512])
{
    *v = (fat_volume_t){0};
    if (fat_le16(b + 510) != 0xaa55 || !*sectors || (uint64_t)*lba + *sectors > (1ULL << 32))
        return FAT_INVALID;
    /* exFAT keeps boot code where a partition table would be. */
    if (!memcmp(b + 3, "EXFAT   ", 8))
        return FAT_INVALID;
    if (*lba || ((b[0] == 0xeb || b[0] == 0xe9) && fat_le16(b + 11) == 512))
        return boot(v, *lba, *sectors, b);
    for (unsigned i = 0; i < 4; ++i) {
        const uint8_t *p = b + 446 + 16 * i;
        unsigned type = p[4];
        if (type != 4 && type != 6 && type != 11 && type != 12 && type != 14)
            continue;
        uint32_t at = fat_le32(p + 8), count = fat_le32(p + 12);
        if (!at || !count || (uint64_t)at + count > *sectors)
            return FAT_INVALID;
        *lba = at;
        *sectors = count;
        return FAT_READ;
    }
    return FAT_INVALID;
}

static enum fat_result first(fat_t *f, const uint8_t *b)
{
    if (!f->size || (!f->out && (!f->sink || !f->name)))
        return FAT_INVALID;
    enum fat_result result = fat_mount(&f->volume, &f->lba, &f->sectors, b);
    if (result != FAT_MATCH)
        return result;
    if (f->volume.wide)
        return follow(f, f->volume.root_cluster);
    f->lba = f->volume.root;
    f->phase = CONTENT;
    return FAT_READ;
}

static enum fat_result advance(fat_t *f)
{
    if (!f->cluster) {
        if (f->lba + 1 == f->volume.data)
            return FAT_EMPTY;
    } else if (++f->position == f->volume.span || (f->file && f->copied == f->size)) {
        f->phase = LINK;
        f->lba = f->volume.fat + f->cluster / (f->volume.wide ? 128 : 256);
        return FAT_READ;
    }
    ++f->lba;
    return FAT_READ;
}

static enum fat_result link_sector(fat_t *f, const uint8_t *p)
{
    uint32_t next = fat_entry(&f->volume, p, f->cluster);
    if (fat_last(&f->volume, next)) {
        if (!f->file)
            return FAT_EMPTY;
        return f->copied == f->size ? FAT_MATCH : FAT_INVALID;
    }
    if ((f->file && f->copied == f->size) || next == f->cluster)
        return FAT_INVALID;
    return follow(f, next);
}

static enum fat_result directory(fat_t *f, const uint8_t *b)
{
    /* Bound the search even if the directory cluster chain forms a loop. */
    if (!f->slot && ++f->visits > MAX_DIR_SECTORS)
        return FAT_INVALID;
    while (f->slot < 16) {
        const uint8_t *p = b + 32 * f->slot++;
        if (!p[0])
            return FAT_EMPTY;
        if (p[0] == 0xe5 || (p[11] & 8)) /* deleted, volume label or LFN */
            continue;
        uint32_t cluster = fat_le16(p + 26);
        if (f->volume.wide)
            cluster |= (uint32_t)(fat_le16(p + 20) & 0x0fff) << 16;
        if (f->sink) {
            if ((p[11] & 16) || memcmp(p, f->name, 11))
                continue;
            uint32_t size = fat_le32(p + 28);
            if (!size || size > f->size)
                return FAT_REJECTED;
            f->size = size;
            f->file = true;
            return follow(f, cluster);
        }
        if (!f->apps) {
            if (!(p[11] & 16) || memcmp(p, "APPS       ", 11))
                continue;
            f->apps = true;
            f->slot = f->visits = 0;
            return follow(f, cluster);
        }
        if ((p[11] & 16) || fat_le32(p + 28) != f->size || memcmp(p + 8, "APP", 3))
            continue;
        f->dir_lba = f->lba;
        f->dir_cluster = f->cluster;
        f->dir_position = f->position;
        f->file = true;
        return follow(f, cluster);
    }
    f->slot = 0;
    return advance(f);
}

void fat_begin(fat_t *f, uint64_t sectors, uint8_t *out, uint32_t size)
{
    *f = (fat_t){.sectors = sectors, .out = out, .size = size};
}

void fat_stream(fat_t *f, uint64_t sectors, const char name[11], uint32_t limit,
                fat_sink_t sink, void *context)
{
    *f = (fat_t){.sectors = sectors, .name = name, .size = limit, .sink = sink, .context = context};
}

void fat_more(fat_t *f)
{
    f->lba = f->dir_lba;
    f->cluster = f->dir_cluster;
    f->position = f->dir_position;
    f->phase = CONTENT;
    f->copied = 0;
    f->file = false;
}

enum fat_result fat_feed(fat_t *f, const uint8_t sector[512])
{
    enum fat_result result;
    switch (f->phase) {
    case FIRST: result = first(f, sector); break;
    case LINK: result = link_sector(f, sector); break;
    case CONTENT:
        if (!f->file) {
            result = directory(f, sector);
        } else {
            unsigned n = f->size - f->copied;
            if (n > 512)
                n = 512;
            if (f->sink) {
                if (!f->sink(f->context, sector, n)) {
                    result = FAT_REJECTED;
                    break;
                }
            } else {
                memcpy(f->out + f->copied, sector, n);
            }
            f->copied += n;
            result = advance(f);
        }
        break;
    default: return FAT_INVALID;
    }
    if (result != FAT_READ)
        f->phase = DONE;
    return result;
}
