/* SumiOS file handles live here, outside the package's 48 KiB state. */
#include "files.h"
#include "blocks.h"
#include "directory.h"
#include "../../../components/system/src/fat.h"
#include <string.h>

struct os_file {
    chain_t chain;
    uint32_t size, position;
    item_t original;
    bool writer, append, dirty, temporary;
    os_error_t failed;
    uint32_t page, lba;
    uint8_t bytes[512];
};

struct os_folder {
    directory_t dir;
};

typedef struct {
    union {
        os_file_t file;
        os_folder_t folder;
    };
    uint32_t generation;
    bool directory;
} slot_t;
static slot_t slots[FILES_OPEN];

static uint16_t used; /* The lowest bits are for `slots`, then `guests`, then `own`. */
static bool lent; /* The table is somebody else's memory, see s3_files_lend. */
/* The Portal's own table, which is memory of its mode alone. */
static slot_t guests[FILES_OPEN];
static bool guest; /* The caller is the Portal, see s3_files_guest. */
/* The system's one, in memory it has lent, see s3_files_own. */
static slot_t *own;
static bool owner;
_Static_assert(sizeof(slot_t) <= S3_FILES_OWN && _Alignof(slot_t) <= 8, "room for the system's own file");
enum { OWN = 2 * FILES_OPEN, ALL, TABLE = (1 << FILES_OPEN) - 1 };
_Static_assert(ALL <= 16, "a bit for each open file");

static slot_t *slot_at(unsigned i)
{
    return i < FILES_OPEN ? &slots[i] : i < OWN ? &guests[i - FILES_OPEN] : own;
}

/* The slots that the caller may use. */
static unsigned mine(void)
{
    return owner ? 1u << OWN : guest ? TABLE << FILES_OPEN : TABLE;
}

os_error_t s3_files_guest(bool on, os_error_t error)
{
    os_error_t before = file_error;
    guest = on;
    file_error = error;
    return before;
}

void s3_files_own(void *room)
{
    own = room;
}

os_error_t s3_files_turn(bool on, os_error_t error)
{
    os_error_t before = file_error;
    owner = on;
    file_error = error;
    return before;
}

#ifdef S3_BOOT_APPS
static os_file_t stream;
static uint32_t generation;
static bool streaming;

static bool live_stream(void)
{
    return streaming && volume_live() && generation == volume_generation;
}

void s3_stream_close(void)
{
    if (streaming && !used && live_stream()) {
        volume_sync();
        volume_release();
    }
    streaming = false;
}

bool s3_stream_open(const char *path, uint32_t *size)
{
    os_error_t previous = file_error;
    s3_stream_close();
    item_t item;
    if (volume_lookup(path, &item) && !item.entry.folder && !file_busy(&item, false)) {
        generation = volume_generation;
        stream = (os_file_t){.chain.first = item.first, .size = item.entry.size, .original = item};
        *size = stream.size;
        streaming = true;
    } else if (!used) {
        volume_sync();
        volume_release();
    }
    file_error = previous;
    return streaming;
}
#endif

/* Only its app knows whether an OS_WRITE file is whole, so one left open is
 * dropped and the old content stays. OS_APPEND keeps what was written. */
static void release_files(bool all)
{
    unsigned stays = 0;
    for (unsigned i = 0; i < ALL; ++i) {
        if (!(used & mine() & (1u << i)) || slot_at(i)->directory)
            continue;
        os_file_t *f = &slot_at(i)->file;
        if (!all && f->temporary) {
            stays |= 1u << i;
            continue;
        }
        if (f->writer && !f->append && !f->failed)
            f->failed = OS_FAILED;
        os_close(f);
    }
    used &= ~mine() | stays;
    volume_sync();
#ifdef S3_BOOT_APPS
    if (!live_stream() && !used) /* The other one's files need it. */
#else
    if (!stays)
#endif
        volume_release();
    file_error = OS_OK;
    if (owner || stays)
        return;
    if (guest)
        memset(guests, 0, sizeof guests);
    else if (!lent)
        memset(slots, 0, sizeof slots);
}

void s3_files_release(void)
{
    release_files(true);
}

void s3_files_release_named(void)
{
    release_files(false);
}

void s3_files_wipe(void)
{
    for (unsigned i = 0; i < OWN; ++i) /* The system's own is a picture and seldom there. */
        if (!(used & (1u << i)) && (i >= FILES_OPEN || !lent))
            memset(slot_at(i), 0, sizeof(slot_t));
    volume_wipe();
}

void *s3_files_lend(unsigned size)
{
    if (lent || used || !blocks_lent() || size > sizeof slots)
        return NULL;
    lent = true;
    return memset(slots, 0, sizeof slots);
}

void s3_files_return(void)
{
    if (lent)
        memset(slots, 0, sizeof slots);
    lent = false;
}

bool file_busy(const item_t *item, bool exclusive)
{
#ifdef S3_BOOT_APPS
    if (exclusive && live_stream() && item->parent == stream.original.parent &&
        item->slot == stream.original.slot)
        return true;
#endif
    for (unsigned i = 0; i < ALL; ++i) {
        const slot_t *s = slot_at(i);
        if (!(used & (1u << i)) || s->generation != volume_generation)
            continue;
        if (s->directory) {
            if (item->entry.folder && s->folder.dir.chain.first == item->first)
                return true;
            continue;
        }
        const os_file_t *f = &s->file;
        if (!f->temporary && (exclusive || f->writer) && item->parent == f->original.parent &&
            item->slot == f->original.slot)
            return true;
    }
    return false;
}

static int take(bool folder)
{
    unsigned first = owner ? OWN : guest ? FILES_OPEN : 0;
    uint8_t table = (used & mine()) >> first;
    int slot = lent || (owner && table) ? -1 : place_take(&table);
    if (slot < 0) {
        file_fail(OS_FULL);
        return -1;
    }
    used |= (unsigned)table << first;
    slot += first;
    slot_at(slot)->generation = volume_generation;
    slot_at(slot)->directory = folder;
    return slot;
}

/* Compare before dereferencing even if the package passed a bad pointer, or
 * that of a file which the Portal has open.
 * A remount invalidates existing handles until their owners close them. */
static bool handle(const void *p, bool folder, bool closing)
{
    for (unsigned i = 0; i < ALL; ++i) {
        const slot_t *s = slot_at(i);
        if (p != s || !(used & mine() & (1u << i)) || s->directory != folder)
            continue;
        if (closing)
            used &= ~(1u << i);
        if (!volume_live() || s->generation != volume_generation)
            return file_fail(OS_NO_CARD);
        file_error = OS_OK;
        return true;
    }
    return file_fail(OS_FAILED);
}

bool os_look(const char *path, os_entry_t *entry)
{
    item_t item;
    if (!entry)
        return file_fail(OS_FAILED);
    if (!volume_lookup(path, &item))
        return false;
    *entry = item.entry;
    return true;
}

os_folder_t *os_folder_open(const char *path)
{
    item_t item;
    if (!volume_lookup(path, &item))
        return NULL;
    if (!item.entry.folder) {
        file_fail(OS_NOT_FOUND);
        return NULL;
    }
    int i = take(true);
    if (i < 0)
        return NULL;
    slot_at(i)->folder = (os_folder_t){.dir.chain.first = item.first};
    return &slot_at(i)->folder;
}

bool os_folder_next(os_folder_t *folder, os_entry_t *entry)
{
    item_t item;
    if (!entry)
        return file_fail(OS_FAILED);
    if (!handle(folder, true, false) || !volume_next(&folder->dir, &item))
        return false;
    *entry = item.entry;
    return true;
}

void os_folder_close(os_folder_t *folder)
{
    handle(folder, true, true);
}

static bool flush(os_file_t *f)
{
    if (!f->dirty)
        return true;
    if (!volume_commit(f->lba, f->bytes))
        return false;
    f->dirty = false;
    return true;
}

/* The sector of a page that is written, behind the last one with a new cluster. */
static bool place(os_file_t *f, uint32_t page, uint32_t *lba)
{
    if (f->chain.first && volume_sector(&f->chain, page, lba))
        return true;
    return file_error == OS_OK && volume_grow(&f->chain, false) && volume_sector(&f->chain, page, lba);
}

/* The writer builds an independent chain. Never expose old cluster
 * contents, even when seeking forward across multiple pages. */
static bool write_page(os_file_t *f, size_t count)
{
    uint32_t page = f->position / 512;
    if (f->dirty && f->page == page)
        return true;
    if (!flush(f))
        return false;
    if (!place(f, page, &f->lba))
        return false;
    /* The caller immediately replaces all 512 bytes on a full sector
     * write to a scratch file. Keep the existing flush and verification. */
    if (!f->temporary || count < 512) {
        if (page * 512 < f->size) {
            const uint8_t *old = volume_read(f->lba);
            if (!old)
                return false;
            memcpy(f->bytes, old, 512);
        } else {
            memset(f->bytes, 0, 512);
        }
    }
    f->page = page;
    f->dirty = true;
    return true;
}

/* Whole sectors of a scratch file go to the card with one command, as far as
 * they lie side by side there. Returns how many, 0 when it failed. */
static unsigned write_run(os_file_t *f, const uint8_t *source, size_t size)
{
    uint32_t page = f->position / 512, first = 0, lba;
    unsigned count = 0, most = size / 512 < SD_RUN ? size / 512 : SD_RUN;
    if (f->dirty && f->page - page < most)
        f->dirty = false; /* All of it is replaced. */
    if (!flush(f))
        return 0;
    for (; count < most; ++count) {
        if (!place(f, page + count, &lba))
            return 0;
        if (!count)
            first = lba;
        else if (lba != first + count)
            break;
    }
    return volume_commit_run(first, source, count) ? count : 0;
}

static bool write_bytes(os_file_t *f, const uint8_t *source, size_t size)
{
    if (f->failed)
        return file_fail(f->failed);
    if (size > UINT32_MAX - f->position ||
        f->position + size > (uint64_t)volume.clusters * volume.span * 512) {
        f->failed = OS_FULL;
        return file_fail(OS_FULL);
    }
    while (size) {
        unsigned offset = f->position % 512;
        size_t n = 512 - offset;
        if (n > size)
            n = size;
        bool run = f->temporary && source && !offset && size >= 1024;
        if (run)
            n = write_run(f, source, size) * 512;
        if (run ? !n : !write_page(f, n)) {
            f->failed = file_error == OS_OK ? OS_FAILED : file_error;
            return file_fail(f->failed);
        }
        if (run) {
            source += n;
        } else if (source) {
            memcpy(f->bytes + offset, source, n);
            source += n;
        } else {
            memset(f->bytes + offset, 0, n);
        }
        f->position += n;
        if (f->position > f->size)
            f->size = f->position;
        size -= n;
    }
    return true;
}

static bool copy_original(os_file_t *f)
{
    chain_t chain = {.first = f->original.first};
    for (uint32_t pos = 0; pos < f->original.entry.size;) {
        uint8_t copy[512];
        uint32_t lba;
        if (!volume_sector(&chain, pos / 512, &lba))
            return false;
        const uint8_t *b = volume_read(lba);
        if (!b)
            return false;
        size_t n = f->original.entry.size - pos;
        if (n > 512)
            n = 512;
        memcpy(copy, b, n);
        if (!write_bytes(f, copy, n))
            return false;
        pos += n;
    }
    return true;
}

os_file_t *os_open(const char *path, os_mode_t mode)
{
    if (mode == OS_TEMP && path && !*path)
        return s3_temp_open();
    bool writer = mode != OS_READ;
    if (writer && mode != OS_APPEND && mode != OS_WRITE) {
        file_fail(OS_FAILED);
        return NULL;
    }
    if ((used & mine()) == mine()) {
        file_fail(OS_FULL);
        return NULL;
    }
    item_t item;
    if (!volume_lookup(path, &item)) {
        if (!writer || file_error != OS_NOT_FOUND || !directory_new(path, &item))
            return NULL;
    } else {
        if (item.entry.folder) {
            file_fail(writer ? OS_FAILED : OS_NOT_FOUND);
            return NULL;
        }
        if (file_busy(&item, writer) || (writer && (item.attributes & 1))) {
            file_fail(OS_FAILED);
            return NULL;
        }
        if (writer && !volume_check(item.first, item.parent, item.entry.size))
            return NULL;
    }
    int i = take(false);
    if (i < 0)
        return NULL;
    os_file_t *f = &slot_at(i)->file;
    *f = (os_file_t){.original = item, .writer = writer, .append = mode == OS_APPEND};
    if (!writer) {
        f->chain.first = item.first;
        f->size = item.entry.size;
    } else if (mode == OS_APPEND && !copy_original(f)) {
        used &= ~(1u << i);
        if (volume_live())
            volume_free(f->chain.first);
        return NULL;
    }
    return f;
}

bool os_write(os_file_t *file, const void *data, size_t size)
{
    if (!handle(file, false, false))
        return false;
    if (!file->writer)
        return file_fail(OS_FAILED);
    if (!data && size && !file->failed)
        file->failed = OS_FAILED;
    return write_bytes(file, data, size);
}

static size_t read_file(os_file_t *file, void *data, size_t size)
{
    if (size > file->size - file->position)
        size = file->size - file->position;
    size_t done = 0;
    while (done < size) {
        uint32_t lba;
        if (!volume_sector(&file->chain, file->position / 512, &lba)) {
            if (file_error == OS_OK)
                file_fail(OS_FAILED); /* end of chain before end of file */
            break;
        }
        const uint8_t *b = volume_read(lba);
        if (!b)
            break;
        size_t offset = file->position % 512;
        size_t n = 512 - offset;
        if (n > size - done)
            n = size - done;
        memcpy((uint8_t *)data + done, b + offset, n);
        done += n;
        file->position += n;
    }
    return done;
}

size_t os_read(os_file_t *file, void *data, size_t size)
{
    if (!handle(file, false, false))
        return 0;
    if ((file->writer && !file->temporary) || (size && !data)) {
        file_fail(OS_FAILED);
        return 0;
    }
    if (file->temporary && file->failed) {
        file_fail(file->failed);
        return 0;
    }
    if (file->temporary && !flush(file))
        return 0;
    return read_file(file, data, size);
}

#ifdef S3_BOOT_APPS
bool s3_stream_read(uint32_t position, void *data, size_t count)
{
    if (!live_stream() || !data || position > stream.size || count > stream.size - position)
        return false;
    os_error_t previous = file_error;
    file_error = OS_OK;
    stream.position = position;
    bool ok = read_file(&stream, data, count) == count;
    file_error = previous;
    return ok;
}
#endif

bool os_seek(os_file_t *file, uint32_t position)
{
    if (!handle(file, false, false))
        return false;
    if (file->writer && position > file->size) {
        file->position = file->size;
        return write_bytes(file, NULL, position - file->size);
    }
    file->position = position > file->size ? file->size : position;
    return true;
}

int file_reach(os_file_t *file, uint32_t position)
{
    if (!os_seek(file, position))
        return -1;
    chain_t *chain = &file->chain;
    uint32_t lba, target = file->position / 512 / volume.span, last = UINT32_MAX;
    if (file->position == file->size)
        return 1;
    if ((!chain->current || target < chain->index) && !volume_sector(chain, 0, &lba))
        return -1;
    for (unsigned read = 0; chain->index < target;) {
        uint32_t table = chain->current / (volume.wide ? 128 : 256);
        if (table != last && read++ == FILE_REACH)
            return 0;
        last = table;
        if (!volume_sector(chain, (chain->index + 1) * volume.span, &lba)) {
            if (file_error == OS_OK)
                file_fail(OS_FAILED); /* end of chain before end of file */
            return -1;
        }
    }
    return 1;
}

os_file_t *s3_temp_open(void)
{
    if (!volume_ready())
        return NULL;
    int slot = take(false);
    if (slot < 0)
        return NULL;
    os_file_t *f = &slot_at(slot)->file;
    *f = (os_file_t){.writer = true, .temporary = true};
    return f;
}

bool s3_temp_read(os_file_t *file, uint32_t at, void *data, size_t size)
{
    if (!handle(file, false, false) || !file->temporary || file->failed || at > file->size ||
        size > file->size - at || !flush(file))
        return false;
    uint32_t position = file->position;
    file->position = at;
    bool ok = read_file(file, data, size) == size;
    file->position = position;
    return ok;
}

bool s3_temp_finish(os_file_t *file, const char *path)
{
    if (!handle(file, false, false) || !file->temporary)
        return false;
    if (!path || file->failed)
        return os_close(file);
    if (!handle(file, false, true))
        return false;
    if (flush(file) && directory_publish_new(path, file->chain.first, file->size))
        return true;
    /* A failed physical write unmounts the card. Only free on a known
     * live volume, where no short entry has been committed. */
    os_error_t error = file_error;
    if (volume_live())
        volume_free(file->chain.first);
    return file_fail(error);
}

bool os_close(os_file_t *file)
{
    if (!handle(file, false, true))
        return false;
    if (!file->writer)
        return true;
    if (file->failed) {
        if (!volume_free(file->chain.first))
            return false;
        return file_fail(file->failed);
    }
    if (file->temporary)
        return volume_free(file->chain.first);
    if (!flush(file) || !directory_replace(&file->original, file->chain.first, file->size))
        return false;
    return volume_shared(&file->original) || volume_free(file->original.first);
}

bool s3_temp_replace(os_file_t *file, const char *path)
{
    item_t old;
    if (!handle(file, false, false) || !file->temporary)
        return false;
    if (file->failed || !path || (!volume_lookup(path, &old) && file_error == OS_NOT_FOUND))
        return s3_temp_finish(file, path);
    os_error_t error = file_error;
    if (!handle(file, false, true))
        return false;
    if (error == OS_OK && old.entry.folder)
        error = OS_EXISTS;
    else if (error == OS_OK && (file_busy(&old, true) || (old.attributes & 1)))
        error = OS_FAILED;
    if (error == OS_OK && volume_check(old.first, old.parent, old.entry.size) && flush(file) &&
        directory_replace(&old, file->chain.first, file->size)) {
        /* The new file is there. Clusters that stay taken do no harm. */
        if (!volume_shared(&old))
            volume_free(old.first);
        file_error = OS_OK;
        return true;
    }
    if (error == OS_OK)
        error = file_error;
    if (volume_live())
        volume_free(file->chain.first);
    return file_fail(error);
}

uint32_t file_place(const os_folder_t *folder)
{
    return handle(folder, true, false) ? folder->dir.slot : 0;
}

void file_resume(os_folder_t *folder, uint32_t place)
{
    if (handle(folder, true, false))
        folder->dir.slot = place;
}

bool file_held(const char *path)
{
    item_t item;
    return volume_lookup(path, &item) && file_busy(&item, true);
}

bool file_storable(const char *path)
{
    while (*path++ == '/' && *path) {
        size_t length = strcspn(path, "/");
        if (!fat_component(path, length, NULL))
            return false;
        path += length;
    }
    return true;
}
