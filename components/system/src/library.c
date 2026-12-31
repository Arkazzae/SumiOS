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
    uint16_t opens; /* Offset of the endings of the files it opens, 0 for none. */
    uint16_t zero;
    char file[]; /* Its name in the folder, then the endings, the names and the icon. */
} entry_t;

enum {
    MAGIC = 0x324C4853, /* "SHL2". It was "SHLF" before the entries had `opens`. */
    FLASH = 0x8000,
    SECTOR = CATALOG_SECTOR,
    HEAD = CATALOG_SECTOR, /* What is read of a new file: up to its cover. */
};

static const uint32_t zero;

static uint32_t shelf_at(const library_t *l)
{
    return l->last * OS_APP_PAGE;
}

static const entry_t *entry_in(const uint8_t *page, uint32_t at)
{
    return (const entry_t *)(const void *)(page + at);
}

static const entry_t *entry(const library_t *l, uint32_t word)
{
    return entry_in(l->catalog.flash + shelf_at(l), word * 4);
}

static bool ends(const char *s, size_t n)
{
    return memchr(s, 0, n);
}

/* Whether the strings, the endings, the names and the icon of entry `e` of `n` bytes lie inside it.
 * The checksum already says that the shelf was written here, so this only keeps a mistake from
 * reading on. */
static bool entry_ok(const entry_t *e, uint32_t n)
{
    uint32_t file = sizeof *e, end = e->icon ? e->icon : n;
    uint32_t after_opens = e->names ? e->names : end;
    uint32_t after_file = e->opens ? e->opens : after_opens;
    return ends(e->id, sizeof e->id) && ends(e->name, sizeof e->name) &&
           ends(e->version, sizeof e->version) && (!e->icon || end < n) &&
           after_file > file && after_file <= end &&
           ends(e->file, after_file - file) && strlen(e->file) <= LIBRARY_NAME_MAX &&
           (!e->opens || (e->opens < after_opens &&
                          catalog_opens_size((const char *)e + e->opens, after_opens - e->opens))) &&
           (!e->names || (e->names < end &&
                          ends((const char *)e + e->names, end - e->names)));
}

uint32_t library_shelf(const uint8_t *page)
{
    const shelf_t *s = (const shelf_t *)(const void *)page;
    if (s->magic != MAGIC || s->bytes < sizeof *s || s->bytes > OS_APP_PAGE ||
        s->bytes % 4 || catalog_crc(0, s + 1, s->bytes - sizeof *s) != s->crc)
        return 0;
    int count = 0;
    for (uint32_t at = sizeof *s, n; at < s->bytes; at += n, count++) {
        n = entry_in(page, at)->length;
        if (n < sizeof(entry_t) || n % 4 || n > s->bytes - at || count == LIBRARY_SHELF_MAX ||
            !entry_ok(entry_in(page, at), n))
            return 0;
    }
    return s->bytes;
}

/* The size of a shelf that is whole and was written here, otherwise 0. */
static uint32_t shelf_bytes(const library_t *l)
{
    return l->waiting ? 0 : library_shelf(l->catalog.flash + shelf_at(l));
}

bool library_shelved(const uint8_t *page, uint32_t bytes, uint32_t *at, library_shelved_t *out)
{
    if (!*at)
        *at = sizeof(shelf_t);
    while (*at < bytes) {
        const entry_t *e = entry_in(page, *at);
        *at += e->length;
        if (e->other)
            continue;
        const char *start = (const char *)e;
        *out = (library_shelved_t){e->id,   e->name, e->version, e->names ? start + e->names : NULL,
                                   e->opens ? start + e->opens : NULL, e->size, e->crc};
        return true;
    }
    return false;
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
    l->generation++;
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

bool library_newer(const char *version, uint32_t crc, const os_package_t *flash)
{
    int newer = catalog_compare(version, flash->version);
    return newer > 0 || (!newer && crc != flash->crc);
}

static bool wins(const entry_t *e, const os_package_t *p)
{
    return library_newer(e->version, e->crc, p);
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
        bool flash = !e || !wins(e, p);
        a = (library_app_t){p->id,
                            p->name,
                            p->name,
                            flash ? p->version : e->version,
                            p->icon ? (const uint8_t *)p + p->icon : NULL,
                            os_package_group(p),
                            flash,
                            true};
        if (os_package_names(p))
            names = (const char *)p + os_package_names(p);
    } else {
        const entry_t *e = entry(l, v);
        a = (library_app_t){
            e->id,    e->name, e->name, e->version, e->icon ? (const uint8_t *)e + e->icon : NULL,
            e->group, false,   false};
        if (e->names)
            names = (const char *)e + e->names;
    }
    const char *in = names ? catalog_name_in(names, language) : NULL;
    if (in)
        a.name = in;
    return a;
}

const uint8_t *library_cover(const library_t *l, int i)
{
    uint16_t v = l->list[i];
    if (!(v & FLASH))
        return NULL;
    const os_package_t *p = catalog_app(&l->catalog, v & ~FLASH);
    return catalog_cover_ok(p) ? (const uint8_t *)p + p->cover : NULL;
}

bool library_cover_file(const library_t *l, int i, library_cover_file_t *file)
{
    return !(l->list[i] & FLASH) && library_card_file(l, i, file);
}

bool library_card_file(const library_t *l, int i, library_cover_file_t *file)
{
    uint16_t v = l->list[i];
    const entry_t *e = v & FLASH ? twin(l, v & ~FLASH) : entry(l, v);
    size_t n = e ? strlen(e->file) : 0;
    if (!n || n > LIBRARY_NAME_MAX)
        return false;
    memcpy(file->name, e->file, n + 1);
    file->size = e->size;
    file->crc = e->crc;
    return true;
}

/* The header is read again, as the file may have changed since the shelf was made, and then the
 * file up to the cover, as reading goes only forwards. The cover follows the names and the icon,
 * so that is a few hundred bytes. */
bool library_read_cover(const library_t *l, const library_cover_file_t *file, uint8_t *to)
{
    /* Not the fields after the cover, as an older package has its names or its cover there. */
    os_package_t head = {0};
    enum { READ = offsetof(os_package_t, cover) + 4 };
    if (!l->open(file->name))
        return false;
    bool ok = l->read(&head, READ) == READ && head.magic == OS_PACKAGE_MAGIC &&
              head.size == file->size && head.crc == file->crc && catalog_cover_ok(&head);
    for (uint32_t at = READ, n; ok && at < head.cover; at += n) {
        n = head.cover - at < OS_COVER_BYTES ? head.cover - at : OS_COVER_BYTES;
        ok = l->read(to, n) == n;
    }
    ok = ok && l->read(to, OS_COVER_BYTES) == OS_COVER_BYTES;
    l->close();
    return ok;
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

/* A look at the folder, at the start of `work`: what the shelf held when it started, then what the
 * folder holds. The entries of new files follow in `work`, after a sector for reading a file. */
typedef struct {
    uint32_t generation; /* Of the library when the look started. */
    uint32_t shelf, old; /* Bytes and fingerprint of the shelf then, 0 for none. */
    uint32_t bytes;      /* Of the new entries. */
    uint32_t looked;     /* The fingerprint of the files looked at. */
    int entries;         /* Of the shelf when the look started. */
    int kept, added;     /* Its entries that stay, and the new ones. */
    bool card, failed, same, more;
    uint8_t keep[(LIBRARY_SHELF_MAX + 7) / 8];
    uint32_t hash[LIBRARY_SHELF_MAX]; /* Of each entry. */
} look_t;

_Static_assert(sizeof(look_t) <= LIBRARY_LOOK, "a look fits its part of the work");
_Static_assert(LIBRARY_LOOK % 4 == 0 && HEAD == SECTOR, "a sector after the look");

static look_t *look_of(uint8_t *work)
{
    return (look_t *)(void *)work;
}

/* Even with the longest file names the page holds the essentials of every entry. */
enum { BASE_MAX = (sizeof(entry_t) + LIBRARY_NAME_MAX + 4) & ~3u };
_Static_assert(sizeof(shelf_t) + LIBRARY_SHELF_MAX * BASE_MAX <= OS_APP_PAGE,
               "file names fit the shelf");

/* Whether the head of file `f` can be read now. */
static bool readable(const library_t *l, const library_file_t *f, uint8_t *head)
{
    uint32_t n = f->size < HEAD ? f->size : HEAD;
    bool opened = l->open(f->name), read = opened && l->read(head, n) == n;
    if (opened)
        l->close();
    return read;
}

/* Adds the entry of new file `f` to the look: a package, or a file that is not one. False when the
 * card did not give the file, or when there is no memory left for its entry in this look. */
static bool add(const library_t *l, look_t *k, const library_file_t *f, uint8_t *head,
                uint8_t *added)
{
    uint32_t n = f->size < HEAD ? f->size : HEAD;
    if (!readable(l, f, head))
        return false;
    const os_package_t *p = (const os_package_t *)(const void *)head;
    uint32_t file = (uint32_t)strlen(f->name) + 1, opens = 0, names = 0, icon = 0;
    bool package = !catalog_check(p, f->size, n) && p->size == f->size;
    entry_t e = {.other = 1, .size = f->size, .changed = f->changed};
    const char *endings = package ? catalog_opens(p, n) : NULL;
    if (package) {
        opens = endings ? catalog_opens_size(endings, OS_OPENS_MAX * (OS_ENDING_MAX + 1) + 1) : 0;
        names = catalog_names_size(p);
        icon = catalog_icon_size(p);
        e = (entry_t){
            .names = (uint16_t)(names ? sizeof e + file + opens : 0),
            .icon = (uint16_t)(icon ? sizeof e + file + opens + names : 0),
            .group = os_package_group(p),
            .size = p->size,
            .crc = p->crc,
            .changed = f->changed,
            .api = p->api,
            .needs = p->needs,
            .opens = (uint16_t)(opens ? sizeof e + file : 0),
        };
        memcpy(e.id, p->id, sizeof e.id);
        memcpy(e.name, p->name, sizeof e.name);
        memcpy(e.version, p->version, sizeof e.version);
    }
    uint32_t size = sizeof e + file + opens + names + icon;
    e.length = (uint16_t)((size + 3) & ~3u);
    if (k->bytes + e.length > LIBRARY_ADDED) {
        k->more = true;
        return false;
    }
    uint8_t *to = added + k->bytes;
    memcpy(to, &e, sizeof e);
    memcpy(to + sizeof e, f->name, file);
    if (opens)
        memcpy(to + sizeof e + file, endings, opens);
    if (names)
        memcpy(to + sizeof e + file + opens, head + os_package_names(p), names);
    if (icon)
        memcpy(to + sizeof e + file + opens + names, head + p->icon, icon);
    memset(to + size, 0, e.length - size);
    k->bytes += e.length;
    k->added++;
    return true;
}

void library_look_start(const library_t *l, uint8_t *work)
{
    look_t *k = look_of(work);
    const shelf_t *old = (const shelf_t *)(const void *)(l->catalog.flash + shelf_at(l));
    k->generation = l->generation;
    k->shelf = l->shelf;
    k->old = l->shelf ? old->fingerprint : 0;
    k->entries = 0;
    for (uint32_t at = sizeof *old; at < l->shelf; at += entry(l, at / 4)->length) {
        const entry_t *e = entry(l, at / 4);
        k->hash[k->entries++] = hash(e->file, e->size, e->changed);
    }
}

static bool kept(const look_t *k, uint32_t h)
{
    for (int i = 0; i < k->entries; i++)
        if (k->hash[i] == h && k->keep[i / 8] >> i % 8 & 1)
            return true;
    return false;
}

bool library_look(const library_t *l, uint8_t *work)
{
    look_t *k = look_of(work);
    uint8_t *head = work + LIBRARY_LOOK, *added = head + HEAD;
    memset(k->keep, 0, sizeof k->keep);
    k->bytes = k->looked = 0;
    k->kept = k->added = 0;
    k->card = k->failed = k->same = k->more = false;

    /* Which files are on the shelf already. */
    library_file_t f;
    uint32_t fingerprint = 0;
    int got = 0, files = 0;
    if (!l->folder())
        return false;
    while ((got = l->next(&f)) > 0) {
        if (!counts(&f))
            continue;
        uint32_t h = hash(f.name, f.size, f.changed);
        fingerprint += h;
        if (files < LIBRARY_SHELF_MAX)
            files++;
        for (int i = 0; i < k->entries; i++)
            if (k->hash[i] == h)
                k->keep[i / 8] |= (uint8_t)(1 << i % 8);
    }
    if (got < 0)
        return false;
    k->card = true;
    fingerprint += !fingerprint;
    /* Older shelves could count a file in the fingerprint but leave out its large icon
     * and the whole entry with it. Fill those holes even in an unchanged folder. */
    k->same = k->shelf && k->old == fingerprint && k->entries == files;
    if (k->same)
        return true;

    /* The folder again, for the new files after the entries that stay. */
    for (int i = 0; i < k->entries; i++) {
        if (k->keep[i / 8] >> i % 8 & 1)
            k->kept++;
    }
    int reads = 0;
    k->failed = !l->folder();
    while (!k->failed && (got = l->next(&f)) > 0) {
        if (!counts(&f))
            continue;
        uint32_t h = hash(f.name, f.size, f.changed);
        /* With the shelf full, a new file is left out as it is, unread. */
        bool fresh = k->kept + k->added < LIBRARY_SHELF_MAX && !kept(k, h), read = true;
        if (fresh && reads == LIBRARY_NEW_MAX) {
            k->more = true;
            continue;
        }
        if (fresh) {
            reads++;
            read = add(l, k, &f, head, added);
        }
        k->looked += read ? h : 0;
    }
    k->failed |= got < 0;
    k->looked += !k->looked;
    return true;
}

/* Measure the entries first, then spend the space left after the fixed fields and file
 * names on endings, then translations, then icons. They already lie in that order. Keeping a
 * prefix can only move data towards the start of the page, as the sector writer requires. */
typedef struct {
    uint32_t base, opens, names, icons;
} space_t;

static void entries(writer_t *w, space_t *space, const uint8_t *data, uint32_t bytes,
                    const uint8_t *keep)
{
    int i = 0;
    for (uint32_t at = 0, n; at < bytes; at += n, i++) {
        const entry_t *e = (const entry_t *)(const void *)(data + at);
        n = e->length;
        if (keep && !(keep[i / 8] >> i % 8 & 1))
            continue;
        uint32_t base = (sizeof *e + (uint32_t)strlen(e->file) + 4) & ~3u;
        uint32_t translated = e->icon ? (e->icon + 3u) & ~3u : n;
        uint32_t opened = e->names ? (e->names + 3u) & ~3u : translated;
        uint32_t opens = opened - base, names = translated - opened, icon = n - translated;
        if (!w) {
            space->base += base;
            space->opens += opens;
            space->names += names;
            continue;
        }
        entry_t header = *e;
        if (opens > space->opens) {
            header.opens = header.names = header.icon = 0;
            header.length = (uint16_t)base;
        } else if (names > space->names) {
            space->opens -= opens;
            header.names = header.icon = 0;
            header.length = (uint16_t)opened;
        } else {
            space->opens -= opens;
            space->names -= names;
            if (icon > space->icons) {
                header.icon = 0;
                header.length = (uint16_t)translated;
            } else {
                space->icons -= icon;
            }
        }
        put(w, &header, sizeof header);
        put(w, data + at + sizeof header, header.length - sizeof header);
    }
}

static void make_way(library_t *l, uint8_t *work);

library_shelf_t library_look_end(library_t *l, uint8_t *work)
{
    look_t *k = look_of(work);
    uint8_t *out = work + LIBRARY_LOOK, *added = out + HEAD;
    l->more = false;
    if (k->generation != l->generation)
        return LIBRARY_AGAIN;
    if (l->waiting)
        make_way(l, out);
    /* The shelf waits for its page, but the list of what is in flash is right as it is. */
    if (l->waiting)
        return LIBRARY_WAITS;
    if (!k->card)
        return LIBRARY_KEPT;
    /* Do not keep an opener waiting on the same batch of unreadable files. */
    l->more = k->more && k->added && !k->failed;
    /* Nothing went, nothing came and the same files were looked at: the shelf stays, and no sector
     * of it is erased. An app whose file was found changed as it was to make room may count as a
     * copy again: it is read once more before it goes. */
    uint32_t fingerprint = k->failed ? 0 : k->looked;
    if (k->same || (k->shelf && k->kept == k->entries && !k->added && fingerprint == k->old)) {
        index_apps(l);
        return LIBRARY_KEPT;
    }

    /* The entries that stay, in their order, then the new ones. */
    const catalog_t *c = &l->catalog;
    writer_t w = {.c = c, .out = out, .shelf = shelf_at(l), .at = sizeof(shelf_t)};
    const uint8_t *old = c->flash + w.shelf + sizeof(shelf_t);
    uint32_t bytes = k->shelf ? k->shelf - sizeof(shelf_t) : 0;
    space_t space = {.base = sizeof(shelf_t)};
    entries(NULL, &space, old, bytes, k->keep);
    entries(NULL, &space, added, k->bytes, NULL);
    if (space.base + space.opens > OS_APP_PAGE)
        space.opens = OS_APP_PAGE - space.base;
    uint32_t left = OS_APP_PAGE - space.base - space.opens;
    if (space.names > left)
        space.names = left;
    space.icons = left - space.names;
    entries(&w, &space, old, bytes, k->keep);
    entries(&w, &space, added, k->bytes, NULL);
    if (w.at % SECTOR)
        flush(&w);
    shelf_t s = {MAGIC, w.crc, w.at, fingerprint};
    if (!w.failed && c->write(shelf_at(l) + 4, &s.crc, sizeof s - 4))
        c->write(shelf_at(l), &s.magic, 4);
    l->shelf = shelf_bytes(l);
    if (!l->shelf)
        l->more = false;
    index_apps(l);
    return LIBRARY_MADE;
}

bool library_refresh(library_t *l, uint8_t *work)
{
    library_look_start(l, work);
    bool card = library_look(l, work);
    library_look_end(l, work);
    return card;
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

/* The first page of the `count` pages in a row whose latest use is longest ago, from page `from` on
 * and among free pages and apps that may go except `keep`, or -1. */
static int choose(const library_t *l, uint32_t from, uint32_t count, int keep)
{
    /* A free page is 0 and an app's page its use and 1, so free pages win over an app that was
     * never opened. */
    enum { STAYS = 257 };
    const catalog_t *c = &l->catalog;
    int best = -1;
    unsigned lowest = STAYS; /* Above any use: a page that stays is never chosen. */
    for (uint32_t page = from; page + count <= l->last; page++) {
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
        int page = choose(l, c->taken, count, i);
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

/* Chooses `count` pages from page `from` on and makes sure that the apps in them may go: one that
 * is not on the card as it is stays, and the room is looked for again. Each app is read again once
 * at most. The first page, or -1. */
static int make_room(library_t *l, uint32_t from, uint32_t count, int keep, uint8_t *work)
{
    const catalog_t *c = &l->catalog;
    _Static_assert(CATALOG_APPS_MAX <= 64, "a bit of `checked` for each app");
    uint64_t checked = 0;
    int page = -1;
    for (bool sure = false; !sure;) {
        if ((page = choose(l, from, count, keep)) < 0)
            return -1;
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
    return page;
}

/* Takes away what is in the pages that make_room chose. The list names apps by their place in the
 * catalog, which the forgetting moves. */
static void clear(library_t *l, uint32_t page, uint32_t count)
{
    for (int i = l->catalog.count; i-- > 0;)
        if (overlaps(&l->catalog, i, page, count))
            catalog_forget(&l->catalog, i);
    index_apps(l);
}

/* Copies the package of entry `e` into flash, in place of apps that may go. `f` is the version in
 * flash, which goes once the copy is whole. `changed` says that the file is not what the shelf
 * says. */
static library_open_t copy(library_t *l, const entry_t *e, int f, uint8_t *work, bool *changed)
{
    catalog_t *c = &l->catalog;
    uint32_t count = (e->size + OS_APP_PAGE - 1) / OS_APP_PAGE;
    int page = make_room(l, c->taken, count, f, work);
    if (page < 0)
        return LIBRARY_FULL;
    if (!l->open(e->file))
        return LIBRARY_GONE;
    clear(l, (uint32_t)page, count);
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

int library_yield(library_t *l, uint32_t pages, bool lose, uint8_t *work)
{
    catalog_t *c = &l->catalog;
    int stuck = 0;
    if (pages > l->last)
        return -1;
    /* Apps are in the order of their pages. One that moves goes behind those looked at here, and
     * the next one takes its number. */
    for (int i = 0; i < c->count && c->first[i] < pages;) {
        const os_package_t *p = catalog_app(c, i);
        uint32_t count = catalog_pages(p), from = c->first[i];
        if (l->copy[i] && on_card(l, i, work)) {
            i++;
            continue;
        }
        int page = make_room(l, pages, count, i, work);
        if (page >= 0) {
            clear(l, (uint32_t)page, count);
            move_t m = {(const uint8_t *)p, work};
            if (!write_package(l, p->id, (uint32_t)page, p->size, from_flash, &m)) {
                memcpy(l->used + page, l->used + from, count);
                l->used_changed = true;
                catalog_keep(c, (uint32_t)page);
                index_apps(l);
                continue;
            }
            catalog_scan(c);
            index_apps(l);
        }
        stuck++;
        i++;
    }
    if (stuck && !lose)
        return stuck;
    while (c->count && c->first[0] < pages)
        catalog_forget(c, 0);
    c->taken = (uint16_t)pages;
    memset(l->used, 0, pages);
    l->used_changed = true;
    index_apps(l);
    return 0;
}

/* Reads the whole folder, however many files are new: opening waits for it anyway. */
static bool look_all(library_t *l, uint8_t *work)
{
    /* Each further pass adds at least one entry in a stable folder. Bound the wait
     * even if its contents change while we read it. */
    for (int pass = 0; pass < LIBRARY_SHELF_MAX; pass++) {
        if (l->working)
            l->working(NULL, 0, 0);
        if (!library_refresh(l, work))
            return false;
        if (!l->more)
            break;
    }
    return true;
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
