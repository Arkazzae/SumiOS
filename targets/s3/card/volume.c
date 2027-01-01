/* Single app, synchronous SDK calls. The package/update reader runs only
 * after all handles have been released and the bus has been stopped. */
#include "volume.h"
#include "blocks.h"
#include "files.h"
#include "../../../components/system/src/fat.h"
#include <string.h>

fat_volume_t volume;
uint32_t volume_generation;
os_error_t file_error;

typedef struct {
    bool valid;
    uint32_t lba;
    uint8_t bytes[SD_BYTES];
} sector_t;

static sector_t data, links;
static uint32_t candidate; /* The next cluster to look at for a free one, 0 before the first. */
static uint32_t available;
/* Without FSInfo: clusters below `counted` are done, `vacant` of them free. */
static uint32_t counted, vacant;
static bool info_changed;
static bool foreign;

bool file_fail(os_error_t error)
{
    file_error = error;
    return false;
}

os_error_t os_error(void)
{
    return file_error;
}

void volume_release(void)
{
    blocks_stop();
    data.valid = links.valid = false;
    volume = (fat_volume_t){0};
}

bool s3_card_foreign(void)
{
    return foreign;
}

bool volume_live(void)
{
    return volume.clusters != 0;
}

static const uint8_t *read_sector(sector_t *buffer, uint32_t lba)
{
    if (!buffer->valid || buffer->lba != lba) {
        if (!blocks_read(lba, buffer->bytes)) {
            volume_release();
            file_fail(OS_NO_CARD);
            return NULL;
        }
        buffer->lba = lba;
        buffer->valid = true;
    }
    return buffer->bytes;
}

void volume_wipe(void)
{
    data = (sector_t){0};
}

const uint8_t *volume_read(uint32_t lba)
{
    return read_sector(&data, lba);
}

bool volume_ready(void)
{
    file_error = OS_OK;
    /* Recheck the directory on each new path lookup. */
    data.valid = false;
    if (volume_live())
        return true;
    foreign = false;
    uint64_t count = blocks_start();
    if (!count)
        return file_fail(OS_NO_CARD);
    ++volume_generation;
    candidate = 0;
    available = UINT32_MAX;
    counted = vacant = 0;
    info_changed = false;
    uint32_t lba = 0;
    for (;;) {
        const uint8_t *b = volume_read(lba);
        if (!b)
            return false;
        enum fat_result r = fat_mount(&volume, &lba, &count, b);
        if (r == FAT_MATCH)
            return true;
        if (r != FAT_READ) {
            volume_release();
            foreign = true;
            return file_fail(OS_FAILED);
        }
    }
}

bool s3_card_here(void)
{
    return volume_ready() && volume_read(0);
}

static bool link_at(uint32_t cluster, uint32_t *next)
{
    uint32_t lba = volume.fat + cluster / (volume.wide ? 128 : 256);
    const uint8_t *block = read_sector(&links, lba);
    if (!block)
        return false;
    *next = fat_entry(&volume, block, cluster);
    return true;
}

/* Return false with OS_OK at the end of a directory chain. Keep a
 * checkpoint at powers of two to detect cycles without a visited bitmap. */
bool volume_sector(chain_t *chain, uint32_t index, uint32_t *lba)
{
    if (!chain->first && !volume.wide) {
        if (index >= volume.data - volume.root)
            return false;
        *lba = volume.root + index;
        return true;
    }
    if (!fat_valid(&volume, chain->first))
        return file_fail(OS_FAILED);
    uint32_t target = index / volume.span;
    if (!chain->current || target < chain->index) {
        chain->current = chain->anchor = chain->first;
        chain->index = 0;
    }
    while (chain->index < target) {
        uint32_t next;
        if (!link_at(chain->current, &next))
            return false;
        if (fat_last(&volume, next))
            return false;
        if (!fat_valid(&volume, next) || next == chain->current || next == chain->first ||
            next == chain->anchor || chain->index + 1 >= volume.clusters)
            return file_fail(OS_FAILED);
        ++chain->index;
        chain->current = next;
        if (!(chain->index & (chain->index - 1)))
            chain->anchor = next;
    }
    *lba = volume.data + (chain->current - 2) * volume.span + index % volume.span;
    return true;
}

bool volume_private;

/* The private mode sees the VPN folder under its own three letters
 * only, never under a short alias or with trailing dots. */
static bool hidden(const char *name)
{
    size_t n = strlen(name);
    if (volume_private)
        return n != 3 && portal_vpn_root(name, n);
    return chat_filename(name) || portal_vpn_root(name, n);
}

/* The system's own files: /chat.txt, /accounts and /vpn with what is
 * inside them under the public rules. Only while volume_private is set. */
static bool private_path(const char *path)
{
    if (!strcmp(path, "/chat.txt") || !strcmp(path, "/accounts") || !strcmp(path, "/vpn"))
        return true;
    size_t skip = !strncmp(path, "/accounts/", 10) ? 9 : !strncmp(path, "/vpn/", 5) ? 4 : 0;
    return skip && path_usable(path + skip);
}

static bool next(directory_t *dir, item_t *out, bool all)
{
    if (dir->ended)
        return false;
    fat_name_t name = {0};
    while (dir->slot < 65536) {
        uint32_t lba;
        if (!volume_sector(&dir->chain, dir->slot / 16, &lba)) {
            dir->ended = file_error == OS_OK;
            return false;
        }
        const uint8_t *b = volume_read(lba);
        if (!b)
            return false;
        const uint8_t *p = b + dir->slot % 16 * 32;
        ++dir->slot;
        if (!*p) {
            dir->ended = true;
            return false;
        }
        if (*p == 0xe5 || *p == '.') {
            name.parts = name.left = 0;
            continue;
        }
        if (p[11] == 15) {
            fat_name_part(&name, p);
            continue;
        }
        if ((p[11] & 8) || !fat_alias(p, out->alias)) {
            name.parts = name.left = 0;
            continue;
        }
        os_entry_t *e = &out->entry;
        out->parts = fat_name_read(&name, p, e->name) ? name.parts : 0;
        name.parts = name.left = 0;
        if (!out->parts)
            memcpy(e->name, out->alias, strlen(out->alias) + 1);
        /* Keep the same private-root boundary as the release firmware,
         * even for an unrelated 8.3 alias of a protected long name. */
        if (!all && dir->chain.first == volume.root_cluster && (hidden(e->name) || hidden(out->alias)))
            continue;
        out->slot = dir->slot - 1;
        memcpy(out->raw, p, 32);
        out->parent = dir->chain.first;
        out->attributes = p[11];
        out->first = fat_le16(p + 26);
        if (volume.wide)
            out->first |= (uint32_t)(fat_le16(p + 20) & 0x0fff) << 16;
        e->folder = (p[11] & 16) != 0;
        e->size = fat_le32(p + 28);
        e->changed = fat_seconds(fat_le16(p + 24), fat_le16(p + 22));
        return true;
    }
    dir->ended = true;
    return false;
}

bool volume_next(directory_t *dir, item_t *out)
{
    return next(dir, out, false);
}

bool volume_child(uint32_t parent, const char *part, size_t length, item_t *out)
{
    directory_t dir = {.chain.first = parent};
    do {
        if (!next(&dir, out, true))
            return file_error == OS_OK ? file_fail(OS_NOT_FOUND) : false;
    } while (!fat_same(out->entry.name, part, length) && !fat_same(out->alias, part, length));
    if (parent == volume.root_cluster && (hidden(out->entry.name) || hidden(out->alias)))
        return file_fail(OS_FAILED);
    if ((out->entry.folder || out->entry.size || out->first) &&
        (!fat_valid(&volume, out->first) || out->first == parent || out->first == volume.root_cluster))
        return file_fail(OS_FAILED);
    return true;
}

static bool lookup(const char *path, item_t *out, uint32_t avoid, const char **leaf)
{
    if (!path || !(volume_private ? private_path(path) : path_usable(path)))
        return file_fail(OS_FAILED);
    if (!volume_ready())
        return false;
    *out = (item_t){.first = volume.root_cluster, .entry = {.folder = true, .name = "/"}};
    const char *part = path + 1;
    while (*part) {
        const char *slash = strchr(part, '/');
        size_t length = slash ? (size_t)(slash - part) : strlen(part);
        if (!fat_component(part, length, NULL))
            return file_fail(OS_FAILED);
        if (!out->entry.folder)
            return file_fail(OS_NOT_FOUND);
        if (avoid && out->first == avoid)
            return file_fail(OS_FAILED);
        if (!slash && leaf) {
            *leaf = part;
            return true;
        }
        if (!volume_child(out->first, part, length, out))
            return false;
        if (!slash)
            break;
        part = slash + 1;
    }
    return !leaf || file_fail(OS_EXISTS);
}

bool volume_lookup(const char *path, item_t *out)
{
    return lookup(path, out, 0, NULL);
}

bool volume_parent(const char *path, uint32_t avoid, uint32_t *parent, const char **leaf)
{
    item_t dir;
    if (!lookup(path, &dir, avoid, leaf))
        return false;
    *parent = dir.first;
    return !(dir.attributes & 1) || file_fail(OS_FAILED);
}

/* The sector of FSInfo, which has a count of free clusters and where to
 * look for one. */
static bool is_info(const uint8_t *p)
{
    return fat_le32(p) == 0x41615252 && fat_le32(p + 484) == 0x61417272 && fat_le32(p + 508) == 0xaa550000;
}

/* At most this many entries of the FAT are looked at. The card may be
 * written between two parts: replace_link corrects what is counted. */
static bool volume_count(uint32_t limit, uint32_t *free_kb, uint32_t *total_kb)
{
    if (!free_kb || !total_kb)
        return file_fail(OS_FAILED);
    if (!volume_ready())
        return false;
    if (volume.info && available == UINT32_MAX && !counted) {
        const uint8_t *b = volume_read(volume.info);
        if (!b)
            return false;
        if (is_info(b) && fat_le32(b + 488) <= volume.clusters)
            available = fat_le32(b + 488);
    }
    if (available == UINT32_MAX) {
        if (!counted)
            counted = 2;
        for (; counted < volume.clusters + 2; ++counted) {
            uint32_t entry;
            if (!limit--) {
                file_error = OS_OK;
                return false;
            }
            if (!link_at(counted, &entry))
                return false;
            if (!entry && fat_valid(&volume, counted))
                ++vacant;
        }
        available = vacant;
    }
    *free_kb = (uint32_t)((uint64_t)available * volume.span / 2);
    *total_kb = (uint32_t)((uint64_t)volume.clusters * volume.span / 2);
    return true;
}

bool os_space(uint32_t *free_kb, uint32_t *total_kb)
{
    return volume_count(UINT32_MAX, free_kb, total_kb);
}

bool volume_space(uint32_t *free_kb, uint32_t *total_kb)
{
    return volume_count(volume.wide ? 4 * 128 : 4 * 256, free_kb, total_kb);
}

static bool program(uint32_t lba, const uint8_t bytes[512])
{
    if (!blocks_write(lba, bytes)) {
        volume_release();
        return file_fail(OS_NO_CARD);
    }
    if (data.lba == lba)
        data.valid = false;
    if (links.lba == lba)
        links.valid = false;
    return true;
}

static bool writable(uint32_t lba)
{
    uint32_t start = volume.wide ? volume.data : volume.root;
    return volume_live() && lba >= start &&
           (uint64_t)lba < volume.data + (uint64_t)volume.clusters * volume.span;
}

uint8_t *volume_edit(uint32_t lba)
{
    if (!writable(lba)) {
        file_fail(OS_FAILED);
        return NULL;
    }
    return volume_read(lba) ? data.bytes : NULL;
}

bool volume_commit(uint32_t lba, const uint8_t bytes[512])
{
    if (!writable(lba))
        return file_fail(OS_FAILED);
    return program(lba, bytes);
}

bool volume_commit_run(uint32_t lba, const uint8_t *bytes, unsigned count)
{
    if (!count || !writable(lba) || !writable(lba + count - 1))
        return file_fail(OS_FAILED);
    if (!blocks_write_run(lba, bytes, count)) {
        volume_release();
        return file_fail(OS_NO_CARD);
    }
    if (data.lba - lba < count)
        data.valid = false;
    return true;
}

/* FSInfo is advisory. Invalidate its count before the first allocation
 * change. A later mount can always count the actual allocation table. The
 * place to look for a free cluster may be old, since every link is looked
 * at before it is taken. */
static bool forget_count(void)
{
    if (!volume.info || info_changed)
        return true;
    const uint8_t *p = volume_read(volume.info);
    if (!p)
        return false;
    if (is_info(p) && fat_le32(p + 488) != UINT32_MAX) {
        if (available == UINT32_MAX && fat_le32(p + 488) <= volume.clusters)
            available = fat_le32(p + 488);
        memset(data.bytes + 488, 255, 4);
        if (!program(volume.info, data.bytes))
            return false;
    }
    info_changed = true;
    return true;
}

bool volume_sync(void)
{
    if (!volume_live() || !info_changed)
        return true;
    /* Where the next search begins: at a free cluster, if there is one left
     * in the same sector of links. */
    uint32_t next = candidate, value = 1;
    while (fat_valid(&volume, next)) {
        if (!link_at(next, &value))
            return false;
        if (!value || !(++next % 128))
            break;
    }
    const uint8_t *p = volume_read(volume.info);
    if (!p)
        return false;
    if (!candidate)
        next = fat_le32(p + 492);
    else if (!fat_valid(&volume, next))
        next = 2;
    if (!is_info(p) || (fat_le32(p + 488) == available && fat_le32(p + 492) == next))
        return true;
    fat_put(data.bytes + 488, available, 4);
    fat_put(data.bytes + 492, next, 4);
    return program(volume.info, data.bytes);
}

/* Whether the loaded sector of links is the same in both tables. FAT32
 * volumes with mirroring off have exactly one active copy. */
static bool mirrored(void)
{
    if (volume.copies != 2)
        return true;
    const uint8_t *other = volume_read(links.lba + volume.fat_sectors);
    return other && (!memcmp(other, links.bytes, 512) || file_fail(OS_FAILED));
}

/* Load the sector with this link to change it. Check mirrored sectors
 * before writing either one. */
static bool open_links(uint32_t cluster)
{
    uint32_t old;
    if (!fat_valid(&volume, cluster))
        return file_fail(OS_FAILED);
    return link_at(cluster, &old) && mirrored() && forget_count();
}

/* In the loaded sector. A card that fails before it is written has to be
 * read anew, with its counts. */
static void set_link(uint32_t cluster, uint32_t value)
{
    unsigned size = volume.wide ? 4 : 2;
    uint32_t mask = volume.wide ? 0x0fffffff : 0xffff;
    uint8_t *entry = links.bytes + cluster % (512 / size) * size;
    uint32_t old = volume.wide ? fat_le32(entry) : fat_le16(entry);
    fat_put(entry, (old & ~mask) | (value & mask), size);
    if (!(old & mask) == !(value & mask))
        return;
    bool freed = old & mask;
    if (available != UINT32_MAX) {
        if (freed)
            available = available < volume.clusters ? available + 1 : UINT32_MAX;
        else
            available = available ? available - 1 : UINT32_MAX;
    } else if (cluster < counted) {
        vacant += freed ? 1 : -1;
    }
}

/* The primary comes last. */
static bool save_links(void)
{
    uint32_t lba = links.lba;
    return (volume.copies != 2 || program(lba + volume.fat_sectors, links.bytes)) &&
           program(lba, links.bytes);
}

static bool replace_link(uint32_t cluster, uint32_t expected, uint32_t value)
{
    if (!open_links(cluster))
        return false;
    if (fat_entry(&volume, links.bytes, cluster) != expected)
        return file_fail(OS_FAILED);
    set_link(cluster, value);
    return save_links();
}

/* A power cut between the two tables leaves a sector different. Which one
 * is right only a check of the whole card tells, so nothing in it is taken
 * and the search goes on behind it. */
static bool reserve(uint32_t *out)
{
    if (!candidate) {
        const uint8_t *p = volume.info ? volume_read(volume.info) : NULL;
        if (volume.info && !p)
            return false;
        candidate = p && is_info(p) ? fat_le32(p + 492) : 2;
    }
    for (uint32_t n = 0; n < volume.clusters; ++n) {
        if (candidate - 2 >= volume.clusters)
            candidate = 2;
        uint32_t index = candidate++, value;
        if (!fat_valid(&volume, index) || index == volume.root_cluster)
            continue;
        if (!link_at(index, &value))
            return false;
        if (value)
            continue;
        if (!mirrored()) {
            if (!volume_live())
                return false;
            candidate = (index | (volume.wide ? 127 : 255)) + 1;
            n += candidate - index - 1; /* Once around at most. */
            continue;
        }
        if (!replace_link(index, 0, UINT32_MAX))
            return false;
        *out = index;
        file_error = OS_OK;
        return true;
    }
    return file_fail(OS_FULL);
}

bool volume_grow(chain_t *chain, bool directory)
{
    uint32_t last = 0, cluster;
    if (chain->first) {
        if (!link_at(chain->current, &last))
            return false;
        if (!fat_last(&volume, last))
            return file_fail(OS_FAILED);
    }
    if (!reserve(&cluster))
        return false;
    if (directory) {
        static const uint8_t empty[512];
        uint32_t base = volume.data + (cluster - 2) * volume.span;
        for (unsigned i = 0; i < volume.span; ++i)
            if (!volume_commit(base + i, empty))
                return false;
    }
    if (chain->first) {
        if (!replace_link(chain->current, last, cluster))
            return false;
        ++chain->index;
    } else {
        chain->first = chain->anchor = cluster;
    }
    chain->current = cluster;
    return true;
}

/* Validate the whole old chain while it is still reachable. A corrupt
 * length, loop, parent or root reference must never reach the free pass. */
bool volume_check(uint32_t first, uint32_t parent, uint32_t size)
{
    if (!first)
        return !size || file_fail(OS_FAILED);
    uint32_t cluster = first, anchor = first;
    for (uint32_t n = 1; n <= volume.clusters; ++n) {
        if (!fat_valid(&volume, cluster) || cluster == parent || cluster == volume.root_cluster)
            return file_fail(OS_FAILED);
        uint32_t next;
        if (!link_at(cluster, &next))
            return false;
        if (fat_last(&volume, next))
            return (uint64_t)n * volume.span * 512 >= size || file_fail(OS_FAILED);
        if (next == first || next == anchor || next == cluster)
            return file_fail(OS_FAILED);
        cluster = next;
        if (!(n & (n - 1)))
            anchor = cluster;
    }
    return file_fail(OS_FAILED);
}

/* A rename writes the new name before it takes the old one away. After a
 * power cut between the two both name one chain. Removing or replacing
 * either then only takes that name, and the file stays under the other.
 * Names in two folders carry a mark for that. When the folder cannot be
 * read the chain is kept as well. */
bool volume_shared(const item_t *item)
{
    if (!item->first)
        return false;
    if (item->raw[12] & ENTRY_MOVING)
        return true;
    directory_t dir = {.chain.first = item->parent};
    item_t other;
    file_error = OS_OK;
    while (next(&dir, &other, true))
        if (other.first == item->first && other.slot != item->slot)
            return true;
    return file_error != OS_OK;
}

/* All links in one sector of the table go with one write. Cluster by
 * cluster a film would stop the screen and the cable for minutes. */
bool volume_free(uint32_t first)
{
    unsigned width = volume.wide ? 128 : 256;
    while (first) {
        if (first == volume.root_cluster)
            return file_fail(OS_FAILED);
        if (!open_links(first))
            return false;
        uint32_t sector = first / width;
        do {
            uint32_t next = fat_entry(&volume, links.bytes, first);
            set_link(first, 0);
            first = fat_last(&volume, next) ? 0 : next;
        } while (first / width == sector && fat_valid(&volume, first) && first != volume.root_cluster);
        if (!save_links())
            return false;
    }
    return true;
}
