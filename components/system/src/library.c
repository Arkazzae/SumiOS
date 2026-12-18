#include "system/library.h"

#include <stddef.h>
#include <string.h>

/* The shelf is a header and the entries one after the other, each where the last one ends. Its
 * first word is written last. Entries are words from the start of the shelf in `list` and `twin`,
 * apps in flash are FLASH and their index in the catalog. */
typedef struct {
    uint32_t magic;
    uint32_t crc;         /* Of everything after this header. */
    uint32_t bytes;       /* Of the shelf. */
    uint32_t fingerprint; /* Of the files it has looked at, 0 when the folder was not read to the
                           * end. A file it could not read, or did not read yet, is left out. */
} shelf_t;

typedef struct {
    uint16_t length;      /* Of the entry, a multiple of 4. */
    uint16_t names, icon; /* Offsets in the entry, 0 for none. */
    uint8_t group;
    uint8_t other; /* Not a package: the file is only named, so that it is not read again. */
    uint32_t size, crc, changed;
    uint16_t api, needs;
    char id[16], name[32], version[16];
    char file[]; /* Its name in the folder, then the names and the icon. */
} entry_t;

enum {
    MAGIC = 0x464C4853, /* "SHLF" */
    FLASH = 0x8000,
    SECTOR = CATALOG_SECTOR,
    HEAD = CATALOG_SECTOR, /* What is read of a new file: the header, the names and the icon. */
};

static const uint32_t zero;

static uint32_t shelf_at(const library_t *l)
{
    return l->last * OS_APP_PAGE;
}

static const entry_t *entry(const library_t *l, uint32_t word)
{
    return (const entry_t *)(const void *)(l->catalog.flash + shelf_at(l) + word * 4);
}

static bool ends(const char *s, size_t n)
{
    return memchr(s, 0, n);
}

/* Whether the strings, the names and the icon of entry `e` of `n` bytes lie inside it. The checksum
 * already says that the shelf was written here, so this only keeps a mistake from reading on. */
static bool entry_ok(const entry_t *e, uint32_t n)
{
    uint32_t file = sizeof *e, rest = n - file;
    return ends(e->id, sizeof e->id) && ends(e->name, sizeof e->name) &&
           ends(e->version, sizeof e->version) && ends(e->file, rest) &&
           (!e->names ||
            (e->names > file && e->names < n && ends((const char *)e + e->names, n - e->names))) &&
           (!e->icon || (e->icon > file && e->icon < n));
}

/* The size of a shelf that is whole and was written here, otherwise 0. */
static uint32_t shelf_bytes(const library_t *l)
{
    const shelf_t *s = (const shelf_t *)(const void *)(l->catalog.flash + shelf_at(l));
    if (l->waiting || s->magic != MAGIC || s->bytes < sizeof *s || s->bytes > OS_APP_PAGE ||
        s->bytes % 4 || catalog_crc(0, s + 1, s->bytes - sizeof *s) != s->crc)
        return 0;
    int count = 0;
    for (uint32_t at = sizeof *s, n; at < s->bytes; at += n, count++) {
        n = entry(l, at / 4)->length;
        if (n < sizeof(entry_t) || n % 4 || n > s->bytes - at || count == LIBRARY_SHELF_MAX ||
            !entry_ok(entry(l, at / 4), n))
            return 0;
    }
    return s->bytes;
}

static const char *id_of(const library_t *l, uint16_t v)
{
    return v & FLASH ? catalog_app(&l->catalog, v & ~FLASH)->id : entry(l, v)->id;
}

/* Where `id` is in the list, or where it would go. */
static int search(const library_t *l, const char *id, bool *found)
{
    int lo = 0, hi = l->count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (strcmp(id_of(l, l->list[mid]), id) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    *found = lo < l->count && !strcmp(id_of(l, l->list[lo]), id);
    return lo;
}

/* Every app in flash, and of the packages on the shelf the newest one of each id. */
static void index_apps(library_t *l)
{
    const catalog_t *c = &l->catalog;
    bool found;
    l->count = 0;
    for (int i = 0; i < c->count; i++) {
        int at = search(l, catalog_app(c, i)->id, &found);
        memmove(l->list + at + 1, l->list + at, (size_t)(l->count - at) * sizeof *l->list);
        l->list[at] = (uint16_t)(FLASH | i);
        l->count++;
        l->twin[i] = 0;
        l->copy[i] = 0;
    }
    for (uint32_t at = sizeof(shelf_t); at < l->shelf; at += entry(l, at / 4)->length) {
        const entry_t *e = entry(l, at / 4);
        if (e->other)
            continue;
        int k = search(l, e->id, &found);
        if (!found) {
            memmove(l->list + k + 1, l->list + k, (size_t)(l->count - k) * sizeof *l->list);
            l->list[k] = (uint16_t)(at / 4);
            l->count++;
            continue;
        }
        uint16_t *best = &l->list[k];
        if (*best & FLASH) {
            int f = *best & ~FLASH;
            const os_package_t *p = catalog_app(c, f);
            if (e->crc == p->crc && e->size == p->size)
                l->copy[f] = (uint16_t)(at / 4);
            best = &l->twin[f];
        }
        if (!*best || catalog_compare(e->version, entry(l, *best)->version) > 0)
            *best = (uint16_t)(at / 4);
    }
}

/* The app that reaches into the shelf's page, or -1. */
static int in_the_way(const library_t *l)
{
    const catalog_t *c = &l->catalog;
    int i = c->count - 1;
    return i >= 0 && c->first[i] + catalog_pages(catalog_app(c, i)) > l->last ? i : -1;
}

void library_start(library_t *l)
{
    /* A system from before the shelf used the whole partition, and an update keeps what it left
     * there. So the last page is looked at too, and an app found in it stays where it is until
     * library_refresh can move it. */
    catalog_t *c = &l->catalog;
    l->last = (uint16_t)(c->pages - 1);
    l->waiting = false;
    catalog_scan(c);
    l->waiting = in_the_way(l) >= 0;
    c->pages = l->waiting ? l->last + 1 : l->last;
    l->shelf = shelf_bytes(l);
    index_apps(l);
}

/* Whether the card's version is the one to open: a newer one, or another build of the same. */
static bool wins(const entry_t *e, const os_package_t *p)
{
    int newer = catalog_compare(e->version, p->version);
    return newer > 0 || (!newer && e->crc != p->crc);
}

static const entry_t *twin(const library_t *l, int f)
{
    return l->twin[f] ? entry(l, l->twin[f]) : NULL;
}

int library_find(const library_t *l, const char *id)
{
    bool found;
    int i = search(l, id, &found);
    return found ? i : -1;
}

library_app_t library_app(const library_t *l, int i, const char *language)
{
    uint16_t v = l->list[i];
    const char *names = NULL;
    library_app_t a;
    if (v & FLASH) {
        const os_package_t *p = catalog_app(&l->catalog, v & ~FLASH);
        const entry_t *e = twin(l, v & ~FLASH);
        a = (library_app_t){p->id,
                            p->name,
                            p->name,
                            p->icon ? (const uint8_t *)p + p->icon : NULL,
                            os_package_group(p),
                            !e || !wins(e, p),
                            true};
        if (os_package_names(p))
            names = (const char *)p + os_package_names(p);
    } else {
        const entry_t *e = entry(l, v);
        a = (library_app_t){
            e->id,    e->name, e->name, e->icon ? (const uint8_t *)e + e->icon : NULL,
            e->group, false,   false};
        if (e->names)
            names = (const char *)e + e->names;
    }
    const char *in = names ? catalog_name_in(names, language) : NULL;
    if (in)
        a.name = in;
    return a;
}

/* --- Reading the folder --- */

static bool counts(const library_file_t *f)
{
    size_t n = strlen(f->name);
    if (f->folder || n <= 4 || n > LIBRARY_NAME_MAX)
        return false;
    const char *end = f->name + n - 4;
    return end[0] == '.' && (end[1] | 32) == 'a' && (end[2] | 32) == 'p' && (end[3] | 32) == 'p';
}

static uint32_t hash(const char *name, uint32_t size, uint32_t changed)
{
    uint32_t h = catalog_crc(0, name, (uint32_t)strlen(name));
    h = catalog_crc(h, &size, sizeof size);
    return catalog_crc(h, &changed, sizeof changed);
}

/* Writes the new shelf one sector at a time, from its start on. Each entry it keeps lies at or
 * after the place it moves to, so a sector is erased only once nothing in it is needed. */
typedef struct {
    const catalog_t *c;
    uint8_t *out; /* The sector being filled. */
    uint32_t shelf, at, crc;
    int entries;
    bool failed;
} writer_t;

static void flush(writer_t *w)
{
    uint32_t sector = (w->at - 1) / SECTOR * SECTOR, skip = sector ? 0 : sizeof(shelf_t);
    uint32_t at = w->shelf + sector, n = w->at - sector - skip;
    if (!w->c->erase(at, SECTOR) || (n && !w->c->write(at + skip, w->out + skip, n)))
        w->failed = true;
}

static void put(writer_t *w, const void *data, uint32_t size)
{
    const uint8_t *p = data;
    w->crc = catalog_crc(w->crc, p, size);
    while (size) {
        uint32_t in = w->at % SECTOR, n = size < SECTOR - in ? size : SECTOR - in;
        memcpy(w->out + in, p, n);
        w->at += n;
        p += n;
        size -= n;
        if (w->at % SECTOR == 0)
            flush(w);
    }
}

static bool room(const writer_t *w, uint32_t length)
{
    return w->entries < LIBRARY_SHELF_MAX && w->at + length <= OS_APP_PAGE;
}

/* Whether an entry for file `f` with nothing else in it still fits. */
static bool fits(const writer_t *w, const library_file_t *f)
{
    return room(w, (uint32_t)(sizeof(entry_t) + strlen(f->name) + 1 + 3) & ~3u);
}

/* Whether the head of file `f` can be read now. */
static bool readable(library_t *l, const library_file_t *f, uint8_t *head)
{
    uint32_t n = f->size < HEAD ? f->size : HEAD;
    bool opened = l->open(f->name), read = opened && l->read(head, n) == n;
    if (opened)
        l->close();
    return read;
}

/* The entry of a new file: a package, or a file that is not one. False when the card did not give
 * the file. */
static bool add(library_t *l, writer_t *w, const library_file_t *f, uint8_t *head)
{
    uint32_t n = f->size < HEAD ? f->size : HEAD;
    if (!readable(l, f, head))
        return false;
    const os_package_t *p = (const os_package_t *)(const void *)head;
    uint32_t file = (uint32_t)strlen(f->name) + 1;
    if (catalog_check(p, f->size, n) || p->size != f->size) {
        entry_t e = {.length = (uint16_t)((sizeof e + file + 3) & ~3u),
                     .other = 1,
                     .size = f->size,
                     .changed = f->changed};
        put(w, &e, sizeof e);
        put(w, f->name, file);
        put(w, &zero, e.length - sizeof e - file);
        w->entries++;
        return true;
    }
    uint32_t names = catalog_names_size(p);
    uint32_t icon = catalog_icon_size(p), size = sizeof(entry_t) + file + names + icon;
    entry_t e = {
        .length = (uint16_t)((size + 3) & ~3u),
        .names = (uint16_t)(names ? sizeof e + file : 0),
        .icon = (uint16_t)(icon ? sizeof e + file + names : 0),
        .group = os_package_group(p),
        .size = p->size,
        .crc = p->crc,
        .changed = f->changed,
        .api = p->api,
        .needs = p->needs,
    };
    if (!room(w, e.length))
        return true; /* Left out, as there is no room for its icon. */
    memcpy(e.id, p->id, sizeof e.id);
    memcpy(e.name, p->name, sizeof e.name);
    memcpy(e.version, p->version, sizeof e.version);
    put(w, &e, sizeof e);
    put(w, f->name, file);
    put(w, head + os_package_names(p), names);
    put(w, head + p->icon, icon);
    put(w, &zero, e.length - size);
    w->entries++;
    return true;
}

typedef struct {
    uint32_t looked; /* The fingerprint of the files looked at. */
    bool added;      /* A new file was read: the shelf changes. */
    bool failed;     /* The folder was not read to the end. */
} second_t;

/* The folder again, past the files on the shelf that stay. With `write`, the new files go on the
 * shelf after them. Without, it only finds out whether one can be read, and stops there. */
static second_t second_look(library_t *l, writer_t *w, bool write, const uint32_t *hashes,
                            int entries, const uint8_t *keep, uint8_t *head)
{
    second_t r = {0};
    library_file_t f;
    int got = 0, reads = 0;
    r.failed = !l->folder();
    l->more = false;
    while (!r.failed && !(r.added && !write) && (got = l->next(&f)) > 0) {
        if (!counts(&f))
            continue;
        uint32_t h = hash(f.name, f.size, f.changed);
        bool kept = false, read = true;
        for (int k = 0; k < entries && !kept; k++)
            kept = hashes[k] == h && keep[k / 8] >> k % 8 & 1;
        /* With the shelf full, a new file is left out as it is, unread. */
        if (!kept && fits(w, &f) && reads == LIBRARY_NEW_MAX) {
            l->more = true;
            continue;
        }
        if (!kept && fits(w, &f)) {
            reads++;
            read = write ? add(l, w, &f, head) : readable(l, &f, head);
            r.added |= read;
        }
        r.looked += read ? h : 0;
        if (l->working)
            l->working(NULL, 0, 0);
    }
    r.failed |= got < 0;
    r.looked += !r.looked;
    return r;
}

static void make_way(library_t *l, uint8_t *work);

bool library_refresh(library_t *l, uint8_t *work)
{
    l->more = false;
    if (l->waiting)
        make_way(l, work);
    /* The shelf waits for its page, but the list of what is in flash is right as it is. */
    if (l->waiting)
        return l->folder();
    const shelf_t *old = (const shelf_t *)(const void *)(l->catalog.flash + shelf_at(l));
    uint32_t *hashes = (uint32_t *)(void *)(work + SECTOR + HEAD);
    uint8_t keep[(LIBRARY_SHELF_MAX + 7) / 8] = {0};
    int entries = 0;
    for (uint32_t at = sizeof *old; at < l->shelf; at += entry(l, at / 4)->length) {
        const entry_t *e = entry(l, at / 4);
        hashes[entries++] = hash(e->file, e->size, e->changed);
    }

    /* Which files are on the shelf already. */
    library_file_t f;
    uint32_t fingerprint = 0;
    int got;
    if (!l->folder())
        return false;
    while ((got = l->next(&f)) > 0) {
        if (l->working)
            l->working(NULL, 0, 0);
        if (!counts(&f))
            continue;
        uint32_t h = hash(f.name, f.size, f.changed);
        fingerprint += h;
        for (int k = 0; k < entries; k++)
            if (hashes[k] == h)
                keep[k / 8] |= (uint8_t)(1 << k % 8);
    }
    if (got < 0)
        return false;
    fingerprint += !fingerprint;
    /* An app whose file was found changed as it was to make room may count as a copy again: it is
     * read once more before it goes. */
    if (l->shelf && old->fingerprint == fingerprint) {
        index_apps(l);
        return true;
    }

    /* The entries that stay, in their order, then the new files. A file that cannot be read is
     * left for the next look, and so are those past LIBRARY_NEW_MAX. */
    writer_t w = {.c = &l->catalog, .out = work, .shelf = shelf_at(l), .at = sizeof *old};
    writer_t staying = w;
    int k = 0;
    for (uint32_t at = sizeof *old; at < l->shelf; at += entry(l, at / 4)->length, k++) {
        if (keep[k / 8] >> k % 8 & 1) {
            staying.at += entry(l, at / 4)->length;
            staying.entries++;
        }
    }
    /* Nothing went: whether anything comes is found out before the shelf's first sector is
     * erased, so that a file that still cannot be read leaves the shelf alone. */
    if (l->shelf && staying.entries == entries) {
        second_t dry = second_look(l, &staying, false, hashes, entries, keep, work + SECTOR);
        if (!dry.failed && !dry.added && dry.looked == old->fingerprint) {
            index_apps(l);
            return true;
        }
    }
    k = 0;
    for (uint32_t at = sizeof *old, n; at < l->shelf; at += n, k++) {
        const entry_t *e = entry(l, at / 4);
        n = e->length;
        if (keep[k / 8] >> k % 8 & 1) {
            put(&w, e, n);
            w.entries++;
        }
    }
    second_t done = second_look(l, &w, true, hashes, entries, keep, work + SECTOR);
    bool failed = done.failed;
    uint32_t looked = done.looked;

    if (w.at % SECTOR)
        flush(&w);
    shelf_t s = {MAGIC, w.crc, w.at, failed ? 0 : looked};
    const catalog_t *c = &l->catalog;
    if (!w.failed && c->write(shelf_at(l) + 4, &s.crc, sizeof s - 4))
        c->write(shelf_at(l), &s.magic, 4);
    l->shelf = shelf_bytes(l);
    index_apps(l);
    return true;
}

/* --- Opening --- */

static void resolve(const library_t *l, const char *id, int *f, const entry_t **e)
{
    bool found;
    int k = search(l, id, &found);
    *f = -1;
    *e = NULL;
    if (found && l->list[k] & FLASH) {
        *f = l->list[k] & ~FLASH;
        *e = twin(l, *f);
    } else if (found) {
        *e = entry(l, l->list[k]);
    }
}

static bool card_wins(const library_t *l, int f, const entry_t *e)
{
    return e && (f < 0 || wins(e, catalog_app(&l->catalog, f)));
}

static library_open_t runs(const library_t *l, uint16_t api, uint16_t needs)
{
    if (api > l->api_max || needs > l->table)
        return LIBRARY_TOO_NEW;
    return api < l->api_min ? LIBRARY_TOO_OLD : LIBRARY_READY;
}

static bool overlaps(const catalog_t *c, int i, uint32_t page, uint32_t count)
{
    return c->first[i] < page + count && c->first[i] + catalog_pages(catalog_app(c, i)) > page;
}

/* The first page of the `count` pages in a row whose latest use is longest ago, among free pages
 * and apps that may go except `keep`, or -1. */
static int choose(const library_t *l, uint32_t count, int keep)
{
    /* A free page is 0 and an app's page its use and 1, so free pages win over an app that was
     * never opened. */
    enum { STAYS = 257 };
    const catalog_t *c = &l->catalog;
    int best = -1;
    unsigned lowest = STAYS; /* Above any use: a page that stays is never chosen. */
    for (uint32_t page = 0; page + count <= l->last; page++) {
        unsigned latest = 0;
        for (int i = 0; i < c->count && latest < lowest; i++) {
            if (!overlaps(c, i, page, count))
                continue;
            if (!l->copy[i] || i == keep)
                latest = STAYS;
            for (uint32_t k = c->first[i];
                 latest < STAYS && k < c->first[i] + catalog_pages(catalog_app(c, i)); k++)
                latest = l->used[k] + 1u > latest ? l->used[k] + 1u : latest;
        }
        if (latest < lowest) {
            lowest = latest;
            best = (int)page;
        }
    }
    return best;
}

/* Gives the next `size` bytes, at most a sector, or NULL if they cannot be had. */
typedef const void *(*source_t)(void *from, uint32_t size);

/* Writes a package of `size` bytes to the pages from `page` on, a sector at a time, with its first
 * word last. NULL if it is there, otherwise why not. */
static const char *write_package(library_t *l, const char *id, uint32_t page, uint32_t size,
                                 source_t next, void *from)
{
    catalog_t *c = &l->catalog;
    catalog_writer_t w;
    catalog_write_start(&w, page, size);
    for (uint32_t done = 0; done < size; done += SECTOR) {
        uint32_t n = size - done < SECTOR ? size - done : SECTOR;
        const void *piece = next(from, n);
        if (!piece)
            return "it could not be read";
        const char *why = catalog_write(c, &w, piece, n);
        if (why)
            return why;
        if (l->working)
            l->working(id, done + n, size);
    }
    return catalog_write_end(c, &w);
}

typedef struct {
    const uint8_t *at;
    uint8_t *work;
} move_t;

/* Through RAM: flash cannot be read while it is written. */
static const void *from_flash(void *from, uint32_t size)
{
    move_t *m = from;
    memcpy(m->work, m->at, size);
    m->at += size;
    return m->work;
}

/* Moves the app in the shelf's page below it. Only free pages can take it: until there is a shelf,
 * no app in flash is known to be on the card. The copy is whole before the app is taken away from
 * where it was, and of two copies of the same package catalog_scan keeps the first, so a cut leaves
 * the app in one place or the other. The app may also be gone already, taken away through the
 * catalog. */
static void make_way(library_t *l, uint8_t *work)
{
    catalog_t *c = &l->catalog;
    int i = in_the_way(l);
    if (i >= 0) {
        const os_package_t *p = catalog_app(c, i);
        uint32_t count = catalog_pages(p), from = c->first[i];
        int page = choose(l, count, i);
        move_t m = {(const uint8_t *)p, work};
        if (page < 0 || write_package(l, p->id, (uint32_t)page, p->size, from_flash, &m))
            return;
        memcpy(l->used + page, l->used + from, count);
        l->used_changed = true;
        catalog_forget(c, i);
    }
    c->pages = l->last;
    catalog_scan(c);
    l->waiting = false;
    index_apps(l);
}

/* Gives the uses new numbers from 1 on in the same order, and returns the highest. */
static unsigned squeeze(uint8_t *used, uint32_t pages)
{
    unsigned rank = 0;
    for (unsigned v = 1; v < 256; v++) {
        bool any = false;
        for (uint32_t k = 0; k < pages; k++) {
            if (used[k] == v) {
                used[k] = (uint8_t)(rank + 1);
                any = true;
            }
        }
        rank += any;
    }
    return rank;
}

static void use(library_t *l, int f)
{
    const catalog_t *c = &l->catalog;
    uint32_t first = c->first[f], end = first + catalog_pages(catalog_app(c, f));
    unsigned top = 0;
    bool latest = true;
    for (uint32_t k = 0; k < c->pages; k++)
        top = l->used[k] > top ? l->used[k] : top;
    for (uint32_t k = first; k < end; k++)
        latest &= top && l->used[k] == top;
    if (latest)
        return;
    if (top == 255)
        top = squeeze(l->used, c->pages);
    memset(l->used + first, (int)top + 1, end - first);
    l->used_changed = true;
}

typedef struct {
    library_t *l;
    const entry_t *e;
    uint8_t *work;
    uint32_t done;
    bool changed;
} card_t;

/* The pieces of the file, which catalog_write checks once they are in flash. Until then its first
 * word is not written, so a later page that starts like a package would be found as one when the
 * copy stops halfway, and nothing has checked that one. Such a file is never copied. */
static const void *from_card(void *from, uint32_t size)
{
    card_t *card = from;
    if (card->l->read(card->work, size) != size)
        return NULL;
    const os_package_t *p = (const os_package_t *)(const void *)card->work;
    if (!card->done && (p->size != card->e->size || p->crc != card->e->crc)) {
        card->changed = true;
        return NULL;
    }
    if (card->done && card->done % OS_APP_PAGE == 0 && size >= 4 && p->magic == OS_PACKAGE_MAGIC)
        return NULL;
    card->done += size;
    return card->work;
}

/* Whether app `i` in flash is on the card as it is, read again byte by byte. The shelf says so
 * from the file's name, size and time, which a file put there in its place may share. */
static bool on_card(library_t *l, int i, uint8_t *work)
{
    const os_package_t *p = catalog_app(&l->catalog, i);
    if (!l->open(entry(l, l->copy[i])->file))
        return false;
    bool same = true;
    for (uint32_t done = 0; same && done < p->size; done += SECTOR) {
        uint32_t n = p->size - done < SECTOR ? p->size - done : SECTOR;
        same = l->read(work, n) == n && !memcmp(work, (const uint8_t *)p + done, n);
        if (l->working)
            l->working(NULL, 0, 0);
    }
    same = same && !l->read(work, 1);
    l->close();
    return same;
}

/* Copies the package of entry `e` into flash, in place of apps that may go. `f` is the version in
 * flash, which goes once the copy is whole. `changed` says that the file is not what the shelf
 * says. */
static library_open_t copy(library_t *l, const entry_t *e, int f, uint8_t *work, bool *changed)
{
    catalog_t *c = &l->catalog;
    uint32_t count = (e->size + OS_APP_PAGE - 1) / OS_APP_PAGE;
    int page;
    /* An app that is not on the card as it is stays, and the room is looked for again. Each app is
     * read again once at most. */
    _Static_assert(CATALOG_APPS_MAX <= 64, "a bit of `checked` for each app");
    uint64_t checked = 0;
    for (bool sure = false; !sure;) {
        if ((page = choose(l, count, f)) < 0)
            return LIBRARY_FULL;
        sure = true;
        for (int i = 0; i < c->count; i++) {
            if (!overlaps(c, i, (uint32_t)page, count) || checked >> i & 1)
                continue;
            checked |= 1ull << i;
            if (!on_card(l, i, work)) {
                l->copy[i] = 0;
                sure = false;
            }
        }
    }
    if (!l->open(e->file))
        return LIBRARY_GONE;
    for (int i = c->count; i-- > 0;)
        if (overlaps(c, i, (uint32_t)page, count))
            catalog_forget(c, i);
    /* The list names apps by their place in the catalog, which the forgetting moved. */
    index_apps(l);
    card_t card = {l, e, work, 0, false};
    const char *why = write_package(l, e->id, (uint32_t)page, e->size, from_card, &card);
    l->close();
    if (why)
        catalog_scan(c);
    else
        catalog_keep(c, (uint32_t)page);
    index_apps(l);
    *changed = card.changed;
    return why ? LIBRARY_GONE : LIBRARY_READY;
}

/* Reads the whole folder, however many files are new: opening waits for it anyway. */
static bool look_all(library_t *l, uint8_t *work)
{
    bool card;
    while ((card = library_refresh(l, work)) && l->more) {
    }
    return card;
}

/* Copies the card's version of `id`, with the shelf made sure of first. `f` becomes the app's index
 * in flash afterwards, whichever version it is. */
static library_open_t fetch(library_t *l, const char *id, uint8_t *work, int *f)
{
    library_open_t why = LIBRARY_NO_CARD;
    for (int tries = 0; tries < 2 && look_all(l, work); tries++) {
        const entry_t *e;
        resolve(l, id, f, &e);
        if (!card_wins(l, *f, e))
            return *f < 0 ? LIBRARY_GONE : LIBRARY_READY;
        if ((why = runs(l, e->api, e->needs)))
            return why;
        bool changed = false;
        why = copy(l, e, *f, work, &changed);
        *f = catalog_find(&l->catalog, id);
        if (!changed)
            return why;
        /* Made again from every file, the shelf will be right. */
        l->catalog.write(shelf_at(l), &zero, sizeof zero);
        l->shelf = 0;
        index_apps(l);
        why = LIBRARY_GONE;
    }
    return why;
}

library_open_t library_open(library_t *l, int i, uint8_t *work, int *index)
{
    char id[sizeof(((os_package_t *)0)->id)];
    memcpy(id, id_of(l, l->list[i]), sizeof id);
    int f;
    const entry_t *e;
    library_open_t why = LIBRARY_READY;
    resolve(l, id, &f, &e);
    if (card_wins(l, f, e))
        why = fetch(l, id, work, &f);
    if (f < 0)
        return why;
    const os_package_t *p = catalog_app(&l->catalog, f);
    if ((why = runs(l, p->api, p->needs)))
        return why;
    use(l, f);
    *index = f;
    return LIBRARY_READY;
}
