/* Directory updates publish the short entry last. No entry may name a
 * chain that has not been written and checked. On deletion the order is
 * reversed. FAT has no journal for a multi-sector rename or free pass. */
#include "directory.h"
#include "files.h"
#include "sumios/system.h"
#include <string.h>

/* A file named .app came, went or changed. The short name says so too, see
 * choose_alias. */
static bool packages;

static void note(const uint8_t raw[32])
{
    packages |= !memcmp(raw + 8, "APP", 3) && !(raw[11] & 16);
}

bool s3_files_packages(void)
{
    bool was = packages;
    packages = false;
    return was;
}

static void set_first(uint8_t *entry, uint32_t cluster)
{
    fat_put(entry + 26, cluster, 2);
    if (volume.wide)
        fat_put(entry + 20, cluster >> 16, 2);
}

static void stamp(uint8_t *entry, bool created)
{
    os_time_t t;
    unsigned date = 33, time = 0; /* 1980-01-01 if the clock is unset */
    if (os_time(&t) && t.year >= 1980 && t.year <= 2107) {
        date = (t.year - 1980) * 512 + t.month * 32 + t.day;
        time = t.hour * 2048 + t.minute * 32 + t.second / 2;
    }
    if (created) {
        fat_put(entry + 14, time, 2);
        fat_put(entry + 16, date, 2);
    }
    fat_put(entry + 18, date, 2);
    fat_put(entry + 22, time, 2);
    fat_put(entry + 24, date, 2);
}

static bool require_free(uint32_t parent, const char *name, const item_t *self)
{
    item_t item;
    file_error = OS_OK;
    if (volume_child(parent, name, strlen(name), &item))
        /* The card ignores letter case, so "Notes" is taken by "notes"
         * itself while that is renamed. */
        return (self && item.parent == self->parent && item.slot == self->slot &&
                strcmp(item.entry.name, name)) || file_fail(OS_EXISTS);
    if (file_error != OS_NOT_FOUND)
        return false;
    file_error = OS_OK;
    return true;
}

/* A stable eight-character alias avoids a quadratic walk through all
 * ~N suffixes for large folders with one common prefix. Keep a plain
 * short extension so the package scanner can still find .app files. */
static bool choose_alias(uint32_t parent, const char *leaf, uint8_t raw[32], fat_name_t *long_name)
{
    if (fat_short(raw, leaf)) {
        long_name->parts = 0;
        return true;
    }
    if (!fat_component(leaf, strlen(leaf), long_name))
        return file_fail(OS_FAILED);
    uint32_t hash = 2166136261u;
    for (const char *p = leaf; *p; ++p)
        hash = (hash ^ (uint8_t)*p) * 16777619u;
    memset(raw, ' ', 11);
    raw[12] = 0;
    const char *dot = strrchr(leaf, '.');
    for (unsigned i = 0; dot && dot[i + 1] && i < 3; ++i) {
        unsigned char c = dot[i + 1];
        if (c >= 'a' && c <= 'z')
            c -= 32;
        raw[8 + i] = ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) ? c : '_';
    }
    for (unsigned k = 0; k < 65536; ++k, ++hash) {
        char alias[FAT_ALIAS_BYTES];
        raw[0] = 'F';
        for (unsigned n = 0; n < 7; ++n)
            raw[7 - n] = "0123456789ABCDEF"[(hash >> (n * 4)) & 15];
        if (!fat_alias(raw, alias))
            return file_fail(OS_FAILED);
        if (require_free(parent, alias, NULL)) {
            long_name->sum = fat_checksum(raw);
            return true;
        }
        if (file_error != OS_EXISTS)
            return false;
    }
    return file_fail(OS_FULL);
}

/* Find contiguous directory slots, even across a cluster boundary.
 * Only the fixed FAT16 root cannot grow. A newly exposed successor
 * must remain an end marker even on media with old data past the end. */
static bool room(uint32_t parent, unsigned count, uint32_t *start)
{
    chain_t chain = {.first = parent};
    unsigned run = 0;
    bool end = false, orphan = false;
    for (uint32_t slot = 0; slot < 65536; ++slot) {
        uint32_t lba;
        if (!volume_sector(&chain, slot / 16, &lba)) {
            if (file_error != OS_OK)
                return false;
            if (!parent)
                return file_fail(OS_FULL);
            if (!volume_grow(&chain, true) || !volume_sector(&chain, slot / 16, &lba))
                return false;
        }
        const uint8_t *b = volume_read(lba);
        if (!b)
            return false;
        const uint8_t *p = b + slot % 16 * 32;
        end |= !p[0];
        if (!end && *p != 0xe5) {
            orphan = p[11] == 15;
            run = 0;
            continue;
        }
        if (orphan && count == 1) {
            /* Never attach a stale long name to a new short entry. */
            if (end) {
                uint8_t *edit = volume_edit(lba);
                if (!edit)
                    return false;
                edit[slot % 16 * 32] = 0xe5;
                if (!volume_commit(lba, edit))
                    return false;
            }
            orphan = false;
            continue;
        }
        if (++run != count)
            continue;
        *start = slot + 1 - count;
        if (end && slot < 65535) {
            if (!volume_sector(&chain, (slot + 1) / 16, &lba))
                return file_error == OS_OK;
            uint8_t *edit = volume_edit(lba);
            if (!edit)
                return false;
            unsigned offset = (slot + 1) % 16 * 32;
            if (edit[offset]) {
                edit[offset] = 0;
                return volume_commit(lba, edit);
            }
        }
        return true;
    }
    return file_fail(OS_FULL);
}

static bool publish(uint32_t parent, const char *leaf, uint8_t raw[32], item_t *created)
{
    fat_name_t name;
    uint32_t slot = 0;
    uint8_t moving = raw[12] & ENTRY_MOVING;
    if (!choose_alias(parent, leaf, raw, &name) || !room(parent, name.parts + 1, &slot))
        return false;
    raw[12] |= moving;
    chain_t dir = {.first = parent};
    unsigned left = name.parts;
    for (;;) {
        uint32_t lba;
        if (!volume_sector(&dir, slot / 16, &lba))
            return file_fail(OS_FAILED);
        uint8_t *b = volume_edit(lba);
        if (!b)
            return false;
        do {
            uint8_t *entry = b + slot % 16 * 32;
            if (!left) {
                note(raw);
                memcpy(entry, raw, 32);
                if (!volume_commit(lba, b))
                    return false;
                if (created) {
                    *created = (item_t){.parent = parent, .slot = slot, .parts = name.parts};
                    memcpy(created->raw, raw, 32);
                }
                return true;
            }
            fat_name_store(entry, &name, left--);
        } while (++slot % 16);
        if (!volume_commit(lba, b))
            return false;
    }
}

static bool create(const char *path, bool folder, item_t *out)
{
    uint32_t parent;
    const char *leaf;
    if (!volume_parent(path, 0, &parent, &leaf) || !require_free(parent, leaf, NULL))
        return false;
    uint8_t raw[32] = {0};
    raw[11] = folder ? 16 : 32;
    stamp(raw, true);
    chain_t chain = {0};
    if (folder) {
        if (!volume_grow(&chain, true))
            return false;
        uint32_t lba;
        if (!volume_sector(&chain, 0, &lba))
            return false;
        uint8_t *b = volume_edit(lba);
        if (!b)
            return false;
        set_first(raw, chain.first);
        memcpy(b, raw, 32);
        memcpy(b, ".          ", 11);
        memcpy(b + 32, b, 32);
        b[33] = '.';
        set_first(b + 32, parent == volume.root_cluster ? 0 : parent);
        if (!volume_commit(lba, b))
            return false;
    }
    if (publish(parent, leaf, raw, out))
        return true;
    if (volume_live() && chain.first)
        volume_free(chain.first);
    return false;
}

bool directory_publish_new(const char *path, uint32_t first, uint32_t size)
{
    uint32_t parent;
    const char *leaf;
    if (!volume_parent(path, 0, &parent, &leaf) || !require_free(parent, leaf, NULL))
        return false;
    uint8_t raw[32] = {0};
    raw[11] = 32;
    stamp(raw, true);
    set_first(raw, first);
    fat_put(raw + 28, size, 4);
    return publish(parent, leaf, raw, NULL);
}

bool directory_new(const char *path, item_t *out)
{
    return create(path, false, out);
}

bool os_make_folder(const char *path)
{
    return create(path, true, NULL);
}

static uint8_t *current(const item_t *item, uint32_t *lba)
{
    chain_t dir = {.first = item->parent};
    if (!volume_sector(&dir, item->slot / 16, lba)) {
        file_fail(OS_FAILED);
        return NULL;
    }
    uint8_t *b = volume_edit(*lba);
    if (b && memcmp(b + item->slot % 16 * 32, item->raw, 32)) {
        file_fail(OS_FAILED);
        return NULL;
    }
    return b;
}

bool directory_replace(const item_t *item, uint32_t first, uint32_t size)
{
    uint32_t lba;
    uint8_t *b = current(item, &lba);
    if (!b)
        return false;
    uint8_t *entry = b + item->slot % 16 * 32;
    stamp(entry, false);
    set_first(entry, first);
    fat_put(entry + 28, size, 4);
    entry[11] |= 32;
    entry[12] &= ~ENTRY_MOVING; /* These clusters have no other name. */
    note(entry);
    return volume_commit(lba, b);
}

static bool mark(item_t *item, bool moving)
{
    uint32_t lba;
    uint8_t *b = current(item, &lba);
    if (!b)
        return false;
    item->raw[12] = moving ? item->raw[12] | ENTRY_MOVING : item->raw[12] & ~ENTRY_MOVING;
    b[item->slot % 16 * 32 + 12] = item->raw[12];
    return volume_commit(lba, b);
}

static bool unlink_entry(const item_t *item)
{
    uint32_t lba;
    uint8_t *b = current(item, &lba);
    if (!b)
        return false;
    note(item->raw);
    uint32_t slot = item->slot;
    chain_t dir = {.first = item->parent};
    for (unsigned n = 0; n <= item->parts; ++n, --slot) {
        if (n && slot % 16 == 15) {
            if (!volume_commit(lba, b) || !volume_sector(&dir, slot / 16, &lba))
                return false;
            b = volume_edit(lba);
            if (!b)
                return false;
        }
        uint8_t *p = b + slot % 16 * 32;
        if (n && (p[11] != 15 || p[13] != fat_checksum(item->raw)))
            return file_fail(OS_FAILED);
        *p = 0xe5;
    }
    return volume_commit(lba, b);
}

static bool mutable_item(const char *path, item_t *item)
{
    if (!volume_lookup(path, item))
        return false;
    if (!path[1] || (item->attributes & 1) || file_busy(item, true))
        return file_fail(OS_FAILED);
    return volume_check(item->first, item->parent, item->entry.size);
}

static bool empty(uint32_t first)
{
    chain_t dir = {.first = first};
    for (unsigned i = 0; i < 4096; ++i) {
        uint32_t lba;
        if (!volume_sector(&dir, i, &lba))
            return file_error == OS_OK;
        const uint8_t *b = volume_read(lba);
        if (!b)
            return false;
        for (unsigned slot = 0; slot < 16; ++slot) {
            const uint8_t *p = b + slot * 32;
            if (!*p)
                return true;
            if (*p == 0xe5)
                continue;
            if (!i && slot < 2 && (p[11] & 16) &&
                !memcmp(p, slot ? "..         " : ".          ", 11))
                continue;
            return file_fail(OS_FAILED);
        }
    }
    return file_fail(OS_FAILED);
}

bool os_remove(const char *path)
{
    item_t item;
    if (!mutable_item(path, &item) || (item.entry.folder && !empty(item.first)))
        return false;
    return unlink_entry(&item) && (volume_shared(&item) || volume_free(item.first));
}

/* Into another folder both names are marked until the old one is gone. */
bool os_rename(const char *from, const char *to)
{
    item_t item, moved;
    uint32_t parent;
    const char *leaf;
    if (!mutable_item(from, &item) ||
        !volume_parent(to, item.entry.folder ? item.first : 0, &parent, &leaf) ||
        !require_free(parent, leaf, &item))
        return false;
    uint32_t dots = 0;
    if (item.entry.folder && item.parent != parent) {
        chain_t dir = {.first = item.first};
        if (!volume_sector(&dir, 0, &dots))
            return false;
        const uint8_t *b = volume_read(dots);
        if (!b)
            return false;
        if (memcmp(b + 32, "..         ", 11) || !(b[43] & 16))
            return file_fail(OS_FAILED);
    }
    bool marks = item.first && item.parent != parent && !(item.raw[12] & ENTRY_MOVING);
    if (marks && !mark(&item, true))
        return false;
    uint8_t raw[32];
    memcpy(raw, item.raw, 32);
    if (!publish(parent, leaf, raw, &moved)) {
        os_error_t error = file_error;
        if (marks && volume_live())
            mark(&item, false);
        return file_fail(error);
    }
    if (dots) {
        uint8_t *b = volume_edit(dots);
        if (!b)
            return false;
        set_first(b + 32, parent == volume.root_cluster ? 0 : parent);
        if (!volume_commit(dots, b))
            return false;
    }
    return unlink_entry(&item) && (!marks || mark(&moved, false));
}
