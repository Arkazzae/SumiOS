/* The shelf: every book in /books, those read lately first, then by title.
 *
 * The list is small records in memory. File names are too long to keep there, so the scan writes
 * them to a file of its own, one record each, and the list points into it. The list itself is
 * saved, so a book keeps its place and its title for sorting. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"

enum { SCAN_PER_STEP = 32, NAME_RECORD = OS_NAME_MAX + 1, SHELF_VERSION = 1, UNSEEN = 0x8000 };

static const char shelf_path[] = "/books/.reader/shelf", names_path[] = "/books/.reader/names";

/* For sorting: lower case, Polish letters as their plain ones, nothing but letters and digits.
 * Cyrillic takes the bytes from 128, with ё as е. */
void sort_key(char *key, const char *title)
{
    static const char from[] = "ąćęłńóśźżĄĆĘŁŃÓŚŹŻ", to[] = "acelnoszzacelnoszz";
    const char *p = title, *end = title + strlen(title);
    size_t n = 0;
    memset(key, 0, sizeof((shelf_entry_t *)0)->key);
    for (uint32_t c; n < sizeof((shelf_entry_t *)0)->key && (c = gfx_utf8(&p, end));) {
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if (c == 0x401 || c == 0x451)
            c = 0x435;
        if (c >= 0x410 && c <= 0x44F) {
            key[n++] = (char)(0x80 + (c - 0x410) % 32);
            continue;
        }
        if (c >= 0x80) {
            const char *f = from;
            for (int i = 0; i < 18; i++) {
                if (gfx_utf8(&f, from + sizeof from - 1) == c) {
                    c = (uint8_t)to[i];
                    break;
                }
            }
        }
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            key[n++] = (char)c;
        else if (c >= 0x80)
            key[n++] = '~'; /* Other letters after the plain ones. */
    }
}

static int order(const void *pa, const void *pb)
{
    const shelf_entry_t *a = pa, *b = pb;
    if (a->recent != b->recent)
        return a->recent > b->recent ? -1 : 1;
    int k = memcmp(a->key, b->key, sizeof a->key);
    if (k)
        return k;
    return a->book < b->book ? -1 : a->book > b->book;
}

static shelf_entry_t *list(app_t *a)
{
    return a->work.job.t.shelf;
}

void shelf_save(app_t *a)
{
    /* A header with the version, the count and a check, then the list as it is in memory. */
    char path[PATH_MAX_ + 4];
    uint8_t header[8] = {SHELF_VERSION, 0, (uint8_t)a->count, (uint8_t)(a->count >> 8)};
    uint32_t check = sum(list(a), a->count * sizeof *list(a));
    memcpy(header + 4, &check, 4);
    snprintf(path, sizeof path, "%s.new", shelf_path);
    os_file_t *file = os_open(path, OS_WRITE);
    if (!file)
        return;
    bool ok = os_write(file, header, sizeof header) &&
              os_write(file, list(a), a->count * sizeof *list(a));
    if (os_close(file) && ok && (os_remove(shelf_path) || os_error() == OS_NOT_FOUND))
        os_rename(path, shelf_path);
    a->shelf_dirty = false;
}

/* The saved list, or an empty one and false. */
static bool load(app_t *a)
{
    uint8_t header[8];
    a->count = 0;
    for (int attempt = 0; attempt < 2; attempt++) {
        char path[PATH_MAX_ + 4];
        snprintf(path, sizeof path, attempt ? "%s.new" : "%s", shelf_path);
        os_file_t *f = os_open(path, OS_READ);
        if (!f)
            continue;
        uint16_t count = 0;
        uint32_t check;
        bool ok = os_read(f, header, sizeof header) == sizeof header &&
                  header[0] == SHELF_VERSION &&
                  (count = (uint16_t)(header[2] | header[3] << 8)) <= SHELF_MAX &&
                  os_read(f, list(a), count * sizeof *list(a)) == count * sizeof *list(a);
        os_close(f);
        memcpy(&check, header + 4, 4);
        if (ok && check == sum(list(a), count * sizeof *list(a))) {
            a->count = count;
            if (attempt)
                os_rename(path, shelf_path);
            return true;
        }
    }
    return false;
}

void shelf_start(app_t *a)
{
    a->scan = SCAN_START;
    a->notice = FINE;
    a->drawn = 0;
    a->needs_about = 0;
    a->about = false;
}

static void scan_begin(app_t *a)
{
    os_entry_t e;
    if (!os_look("/books", &e) || !e.folder) {
        a->notice = os_error() == OS_NO_CARD ? NO_CARD : NO_BOOKS;
        a->count = 0;
        a->scan = SCAN_DONE;
        a->redraw = true;
        return;
    }
    os_make_folder("/books/.reader");
    load(a);
    /* Marked until the scan sees the file, keeping the old record to see whether it moved. */
    for (int i = 0; i < a->count; i++)
        list(a)[i].name |= UNSEEN;
    a->folder = os_folder_open("/books");
    a->names = os_open(names_path, OS_WRITE);
    a->named = 0;
    if (!a->folder || !a->names) {
        a->notice = card_trouble() == CARD_FULL ? CARD_FULL : NO_CARD;
        a->count = 0;
        a->scan = SCAN_DONE;
        a->redraw = true;
        return;
    }
    a->scan = SCAN_FOLDER;
}

static void add(app_t *a, const os_entry_t *e)
{
    bool txt;
    char record[NAME_RECORD];
    if (e->folder || !is_book(e->name, &txt) || a->named == UNSEEN)
        return;
    uint32_t book = hash(e->name, strlen(e->name), HASH_START);
    shelf_entry_t *s = NULL;
    for (int i = 0; i < a->count && !s; i++)
        if (list(a)[i].book == book)
            s = &list(a)[i];
    if (!s) {
        if (a->count == SHELF_MAX)
            return;
        char title[TITLE_MAX];
        s = &list(a)[a->count++];
        memset(s, 0, sizeof *s);
        s->book = book;
        s->progress = UINT16_MAX;
        title_from_name(title, sizeof title, e->name);
        sort_key(s->key, title);
        a->shelf_dirty = true;
    } else if (!s->recent && memchr(s->key, '~', sizeof s->key)) {
        /* An older list has this for every letter that is not Latin. */
        char title[TITLE_MAX], key[sizeof s->key];
        title_from_name(title, sizeof title, e->name);
        sort_key(key, title);
        a->shelf_dirty |= memcmp(s->key, key, sizeof key) != 0;
        memcpy(s->key, key, sizeof key);
    }
    memset(record, 0, sizeof record);
    strcpy(record, e->name);
    if (!os_write(a->names, record, sizeof record))
        a->notice = card_trouble();
    /* The saved list must point at the new record, so a new number is a change. */
    a->shelf_dirty |= s->name != (a->named | UNSEEN);
    s->name = a->named++;
}

static void scan_end(app_t *a)
{
    os_folder_close(a->folder);
    a->folder = NULL;
    if (!os_close(a->names) && a->notice == FINE)
        a->notice = card_trouble();
    a->names = NULL;
    int kept = 0;
    for (int i = 0; i < a->count; i++)
        if (!(list(a)[i].name & UNSEEN))
            list(a)[kept++] = list(a)[i];
    a->shelf_dirty |= kept != a->count;
    a->count = (uint16_t)kept;
    qsort(list(a), a->count, sizeof *list(a), order);
    shelf_touch(a);
    if (a->shelf_dirty)
        shelf_save(a);
    if (!a->count && a->notice == FINE)
        a->notice = NO_BOOKS;
    if (a->chosen >= a->count)
        a->chosen = 0;
    a->scan = SCAN_DONE;
    a->redraw = true;
}

void shelf_step(app_t *a)
{
    os_entry_t e;
    if (a->scan == SCAN_START) {
        scan_begin(a);
    } else if (a->scan == SCAN_LOAD) {
        /* Back from a book in this session: the names are still right. */
        if (!load(a)) {
            a->scan = SCAN_START; /* The saved list is gone: the folder is read again. */
            return;
        }
        shelf_touch(a);
        a->scan = SCAN_DONE;
        a->redraw = true;
    } else if (a->scan == SCAN_FOLDER) {
        for (int i = 0; i < SCAN_PER_STEP; i++) {
            if (!os_folder_next(a->folder, &e)) {
                if (os_error() == OS_NO_CARD)
                    a->notice = NO_CARD;
                scan_end(a);
                return;
            }
            add(a, &e);
        }
    }
}

bool shelf_name(app_t *a, uint16_t i, char *out)
{
    os_file_t *f = os_open(names_path, OS_READ);
    bool ok = f && os_seek(f, (uint32_t)list(a)[i].name * NAME_RECORD) &&
              os_read(f, out, NAME_RECORD) == NAME_RECORD;
    if (f)
        os_close(f);
    out[OS_NAME_MAX] = 0;
    return ok && out[0] && hash(out, strlen(out), HASH_START) == list(a)[i].book;
}

void shelf_touch(app_t *a)
{
    uint32_t newest = 0;
    shelf_entry_t *mine = NULL;
    for (int i = 0; i < a->count; i++) {
        if (list(a)[i].recent > newest)
            newest = list(a)[i].recent;
        if (list(a)[i].book == a->book)
            mine = &list(a)[i];
    }
    if (!mine)
        return;
    if (!a->started) {
        a->chosen = (uint16_t)(mine - list(a)); /* The shelf stands on the book left. */
        return;
    }
    mine->recent = newest + (mine->recent != newest || !newest);
    mine->progress = a->info.pages > 1 ? (uint16_t)(a->page * 1000u / (a->info.pages - 1)) : 0;
    sort_key(mine->key, a->info.title);
    qsort(list(a), a->count, sizeof *list(a), order);
    a->chosen = 0;
    shelf_save(a);
}
