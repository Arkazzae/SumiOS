#include "apps.h"
#include "files.h"
#include "../flash.h"
#include "../boot/loader/sha256.h"
#include "sumios/files.h"
#include "sumios/flash.h"
#include <string.h>

static const s3_apps_board_t *board;
static uint16_t table;
static uint16_t changes;   /* For s3_apps_generation, which is asked every turn. */
static s3_apps_state_t *s; /* In the board's memory, see `memory`. */
static uint32_t lent;      /* The board's count when `s` was made. */
static void *portal;       /* Memory from s3_apps_lend. */

/* The rest of what has to outlast that memory. The system has next to no RAM
 * left for its own state, so this is packed. */
static struct __attribute__((packed, aligned(4))) {
    uint64_t data : S3_LIBRARY_PAGES; /* The pages lent to the open app for data, a bit for each. */
    /* Its piece: the bytes of all of it, 0 when none has begun, the sectors that
     * are there, and where it starts once there is one. Before that `sector`
     * is the one behind the last piece, or 0 for none. */
    uint64_t size : 22, done : 10, sector : 10;
    uint64_t taken : 6;    /* Pages from s3_apps_taken. */
    uint64_t writable : 1;
} own;
_Static_assert(sizeof own == 12 && S3_LIBRARY_PAGES < 1 << 6 && S3_LIBRARY_BYTES < 1 << 22 &&
               S3_LIBRARY_BYTES / CATALOG_SECTOR < 1 << 10, "all of it in its bits");

/* The open app answers for its own time, so what it writes does not put off
 * the restart of one that never returns. */
static void working(void)
{
    if (board && board->working && !own.data)
        board->working();
}

/* --- The catalog's flash --- */

void s3_apps_writable(bool on)
{
    own.writable = on;
}

static bool inside(uint32_t at, uint32_t size)
{
    uint32_t end = (uint32_t)board->flash.pages * OS_APP_PAGE;
    return at >= (uint32_t)own.taken * OS_APP_PAGE && at <= end && size <= end - at;
}

/* Clears what follows the first word of a page, as far as a header goes. What
 * is in a free page may have been data, and then somebody on the web has
 * chosen it: a whole header behind a word that is one bit away from that of a
 * package. An erase that is cut off could change just that bit. */
static const uint8_t zeros[S3_PAGE - 4];
static bool no_header(uint32_t page)
{
    return s3_apps_write(page + 4, zeros, sizeof zeros);
}
_Static_assert((int)CATALOG_HEADER_MIN <= (int)S3_PAGE, "the header in one page of flash");

bool s3_apps_erase(uint32_t at, uint32_t size)
{
    if (!own.writable || !board || at % CATALOG_SECTOR || size % CATALOG_SECTOR || !inside(at, size))
        return false;
    _Alignas(4) uint8_t back[S3_PAGE];
    for (uint32_t sector = at; sector < at + size; sector += CATALOG_SECTOR) {
        if (!(sector % OS_APP_PAGE) && !no_header(sector))
            return false;
        if (!board->flash.erase(sector))
            return false;
        for (uint32_t k = 0; k < CATALOG_SECTOR; k += sizeof back) {
            if (!board->flash.read(sector + k, back, sizeof back))
                return false;
            for (unsigned b = 0; b < sizeof back; ++b)
                if (back[b] != 0xff)
                    return false;
        }
        working();
    }
    return true;
}

/* Through a buffer in RAM, as the data may lie in flash and the board
 * writes whole words inside one flash page. Bytes around the data are
 * written as 0xff, which leaves flash as it is, and only the data is
 * compared when read back. */
bool s3_apps_write(uint32_t at, const void *data, uint32_t size)
{
    if (!own.writable || !board || !inside(at, size) || (!data && size))
        return false;
    if (!size)
        return true;
    const uint8_t *from = data;
    uint32_t end = at + size, last = (end + 3) & ~3u;
    _Alignas(4) uint8_t chunk[S3_PAGE], back[S3_PAGE];
    for (uint32_t start = at & ~3u; start < last;) {
        uint32_t stop = (start / S3_PAGE + 1) * S3_PAGE;
        stop = stop < last ? stop : last;
        uint32_t lo = start < at ? at : start, hi = stop < end ? stop : end;
        unsigned n = stop - start;
        memset(chunk, 0xff, n);
        memcpy(chunk + (lo - start), from + (lo - at), hi - lo);
        if (!board->flash.program(start, chunk, n) || !board->flash.read(start, back, n) ||
            memcmp(back + (lo - start), chunk + (lo - start), hi - lo))
            return false;
        start = stop;
    }
    return true;
}

/* --- /apps through the card's file layer --- */

static const char folder_path[] = "/apps";
/* What a look or an open reads the card with, in the work memory after
 * the library's part. */
typedef struct {
    os_entry_t entry;
    os_folder_t *listing;
    os_file_t *file;
} card_t;
static card_t *card;
_Static_assert(LIBRARY_WORK % 4 == 0 && sizeof(card_t) <= S3_APPS_WORK - LIBRARY_WORK,
               "the card's state in the work memory");

static void stop_listing(void)
{
    if (card && card->listing)
        os_folder_close(card->listing);
    if (card)
        card->listing = NULL;
}

/* A card without the folder has an empty one. */
static bool folder(void)
{
    if (!card)
        return false;
    stop_listing();
    card->listing = os_folder_open(folder_path);
    return card->listing || os_error() == OS_NOT_FOUND;
}

static int next(library_file_t *f)
{
    working();
    if (!card || !card->listing)
        return 0;
    os_entry_t *e = &card->entry;
    if (!os_folder_next(card->listing, e)) {
        bool end = os_error() == OS_OK;
        stop_listing();
        return end ? 0 : -1;
    }
    *f = (library_file_t){e->name, e->size, e->changed, e->folder};
    return 1;
}

static bool open_file(const char *name)
{
    char path[sizeof folder_path + LIBRARY_NAME_MAX + 1];
    size_t n = strlen(name);
    if (!card || n > LIBRARY_NAME_MAX)
        return false;
    memcpy(path, folder_path, sizeof folder_path - 1);
    path[sizeof folder_path - 1] = '/';
    memcpy(path + sizeof folder_path, name, n + 1);
    card->file = os_open(path, OS_READ);
    return card->file;
}

static uint32_t read_file(void *to, uint32_t size)
{
    working();
    return card && card->file ? (uint32_t)os_read(card->file, to, size) : 0;
}

static void close_file(void)
{
    if (card && card->file)
        os_close(card->file);
    if (card)
        card->file = NULL;
}

/* The library closes only what it opened. The volume goes back too,
 * unless a player streams from it. */
static void card_done(void)
{
    stop_listing();
    close_file();
    s3_files_release();
    card = NULL;
}

static void card_start(uint8_t *work)
{
    card = (card_t *)(void *)(work + LIBRARY_WORK);
    card->listing = NULL;
    card->file = NULL;
}

/* --- The list --- */

static void keep_used(void)
{
    if (s->library.used_changed && board->save) {
        board->save(s->library.used);
        s->library.used_changed = false;
    }
}

static catalog_t pages(void)
{
    return (catalog_t){.flash = board->flash.view, .pages = board->flash.pages, .taken = own.taken,
                       .erase = s3_apps_erase, .write = s3_apps_write};
}

/* Finds the apps again, into the memory the board has now. */
static void restart(void *memory)
{
    s = memory;
    memset(s, 0, sizeof *s);
    s->library = (library_t){
        .catalog = pages(),
        .folder = folder, .next = next, .open = open_file, .read = read_file, .close = close_file,
        .api_min = SUMIOS_API, .api_max = SUMIOS_API, .table = table,
    };
    if (!board->load || !board->load(s->library.used))
        memset(s->library.used, 0, sizeof s->library.used);
    library_start(&s->library);
}

/* The state, made again if its memory went to something else since. */
static bool ready(void)
{
    void *memory = !board ? NULL : portal ? portal : board->memory ? board->memory() : NULL;
    if (!memory)
        return false;
    uint32_t now = board->lent ? board->lent() : 0;
    if (memory != s || now != lent) {
        lent = now;
        restart(memory);
    }
    return true;
}

void s3_apps_start(const s3_apps_board_t *b, uint16_t functions)
{
    board = b;
    table = functions;
    s = NULL;
    ++changes;
    ready();
}

void s3_apps_lend(void *memory)
{
    portal = memory;
    s = NULL;
}

bool s3_apps_look(uint8_t *work, bool offer)
{
    if (!work || !ready())
        return false;
    if (offer && board->offer)
        board->offer(work, S3_APPS_WORK);
    card_start(work);
    own.writable = true;
    bool found = false;
    /* Each pass reads at most LIBRARY_NEW_MAX new files. */
    for (int pass = 0; pass < LIBRARY_SHELF_MAX / LIBRARY_NEW_MAX + 1; ++pass) {
        found = library_refresh(&s->library, work);
        if (!found || !s->library.more)
            break;
    }
    own.writable = false;
    card_done();
    keep_used();
    ++changes;
    return found;
}

void s3_apps_taken(unsigned pages)
{
    own.taken = pages < S3_LIBRARY_PAGES ? pages : S3_LIBRARY_PAGES;
    s = NULL;
    ++changes;
}

int s3_apps_yield(unsigned pages, bool lose, uint8_t *work)
{
    if (!work || !ready())
        return -1;
    card_start(work);
    own.writable = true;
    int stuck = library_yield(&s->library, pages, lose, work);
    card_done();
    keep_used();
    /* The guest's installer erases them without s3_apps_erase. */
    for (unsigned page = 0; !stuck && page < pages; ++page)
        if (!no_header(page * OS_APP_PAGE))
            stuck = -1;
    own.writable = false;
    if (!stuck)
        own.taken = pages;
    ++changes;
    return stuck;
}

bool s3_apps_pages(uint8_t *used, uint8_t *guest, uint8_t *index)
{
    if (!ready())
        return false;
    const catalog_t *c = &s->library.catalog;
    *guest = (uint8_t)c->taken;
    *index = s->library.waiting ? 0 : 1;
    *used = 0;
    for (int i = 0; i < c->count; ++i)
        *used += catalog_pages(catalog_app(c, i));
    return true;
}

int s3_apps_count(void)
{
    return ready() ? library_count(&s->library) : 0;
}

uint32_t s3_apps_generation(void)
{
    return changes;
}

static bool there(int k)
{
    return k >= 0 && k < s3_apps_count();
}

library_app_t s3_apps_app(int k, const char *language)
{
    return there(k) ? library_app(&s->library, k, language) : (library_app_t){0};
}

const uint8_t *s3_apps_cover(int k)
{
    return there(k) ? library_cover(&s->library, k) : NULL;
}

bool s3_apps_file(int k, library_cover_file_t *file)
{
    return there(k) && library_card_file(&s->library, k, file);
}

int s3_apps_find(const char *id)
{
    return ready() ? library_find(&s->library, id) : -1;
}

/* Whether an official package has this id and size. Only a filter before
 * a copy: the gate checks the bytes. */
static bool named(const char *id, uint32_t size)
{
    return s3_known_named(board->known, board->known_count, id, size) ||
           (board->named && board->named(id, size));
}

static bool official(const uint8_t sha[32], uint32_t size, const char *id)
{
    return s3_gate_open(s3_gate(sha, size, id, board->known, board->known_count, board->listed));
}

typedef struct {
    const char *id;
    bool found;
} naming_t;

static void same_id(void *context, const official_entry_t *e)
{
    naming_t *n = context;
    n->found |= !strcmp(e->id, n->id);
}

/* Whether an official app has the id, in whatever version. */
static bool titled(const char *id)
{
    for (unsigned i = 0; i < board->known_count; ++i)
        if (!strncmp(board->known[i].id, id, sizeof board->known[i].id))
            return true;
    naming_t n = {.id = id};
    return board->each && board->each(same_id, &n) && n.found;
}

/* A refusal, for the owner of an app that the Store has. */
static s3_apps_open_t refusal(const char *id, s3_apps_open_t why)
{
    return titled(id) ? S3_APPS_UNLISTED : why;
}

/* The owner's answer to a package that is not official, or to its id. */
static s3_apps_open_t says(const char *id, const uint8_t *sha)
{
    s3_apps_open_t why = board->says ? board->says(id, sha) : S3_APPS_FOREIGN;
    return why == S3_APPS_OFF || why == S3_APPS_RESERVED ? refusal(id, why) : why;
}

s3_apps_open_t s3_apps_says(const char *id, const uint8_t *sha256)
{
    return board ? says(id, sha256) : S3_APPS_FOREIGN;
}

static bool allowed(const uint8_t *sha)
{
    return board->allowed && board->allowed(sha);
}

bool s3_apps_official(const char *id, uint32_t size, const uint8_t sha[32])
{
    return board && official(sha, size, id);
}

typedef struct {
    const char *version;
    official_entry_t *best;
} choice_t;

static void newer(void *context, const official_entry_t *e)
{
    choice_t *choice = context;
    official_entry_t *best = choice->best;
    if (e->kind == OFFICIAL_APP && !strcmp(e->id, best->id) &&
        (!choice->version[0] || !strcmp(e->version, choice->version)) &&
        (!best->size || catalog_compare(e->version, best->version) > 0))
        *best = *e;
}

bool s3_apps_offers(void (*entry)(void *, const official_entry_t *), void *context)
{
    return board && board->each && board->each(entry, context);
}

bool s3_apps_newest(const char *id, official_entry_t *newest)
{
    return s3_apps_offer(id, "", newest);
}

bool s3_apps_offer(const char *id, const char *version, official_entry_t *newest)
{
    *newest = (official_entry_t){0};
    if (strlen(id) >= sizeof newest->id)
        return false;
    memcpy(newest->id, id, strlen(id));
    choice_t choice = {version, newest};
    return s3_apps_offers(newer, &choice) && newest->size;
}

uint16_t s3_apps_services(void)
{
    return table;
}

static void digest(const uint8_t *bytes, uint32_t size, uint8_t sha[32])
{
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    for (uint32_t done = 0; done < size; done += CATALOG_SECTOR) {
        uint32_t n = size - done < CATALOG_SECTOR ? size - done : CATALOG_SECTOR;
        s3_sha256_add(&hash, bytes + done, n);
        working();
    }
    s3_sha256_end(&hash, sha);
}

void s3_apps_digest(const os_package_t *p, uint8_t sha[32])
{
    digest((const uint8_t *)p, p->size, sha);
}

bool s3_apps_genuine(const os_package_t *p)
{
    uint8_t sha[32];
    if (!board)
        return false;
    digest((const uint8_t *)p, p->size, sha);
    return official(sha, p->size, p->id);
}

bool s3_apps_may(const os_package_t *p)
{
    uint8_t sha[32];
    if (!board)
        return false;
    digest((const uint8_t *)p, p->size, sha);
    return official(sha, p->size, p->id) || says(p->id, sha) == S3_APPS_READY;
}

bool s3_apps_outside(const os_package_t *p)
{
    uint8_t sha[32];
    if (!board || !allowed(NULL))
        return false;
    digest((const uint8_t *)p, p->size, sha);
    return allowed(sha) && !official(sha, p->size, p->id);
}

const os_package_t *s3_apps_next(unsigned *page)
{
    if (*page < own.taken)
        *page = own.taken;
    while (board && *page < board->flash.pages) {
        const os_package_t *p =
            (const os_package_t *)(const void *)(board->flash.view + *page * OS_APP_PAGE);
        uint32_t room = (board->flash.pages - *page) * OS_APP_PAGE;
        if (catalog_check(p, room, room)) {
            ++*page;
            continue;
        }
        *page += catalog_pages(p);
        return p;
    }
    return NULL;
}

/* The shelf's newest package of this id, as the library picks it. */
static bool shelved(const uint8_t *shelf, uint32_t bytes, const char *id, library_shelved_t *best)
{
    library_shelved_t e;
    bool found = false;
    for (uint32_t at = 0; library_shelved(shelf, bytes, &at, &e);)
        if (!strcmp(e.id, id) && (!found || catalog_compare(e.version, best->version) > 0)) {
            *best = e;
            found = true;
        }
    return found;
}

static bool in_flash(const char *id)
{
    const os_package_t *p;
    for (unsigned page = 0; (p = s3_apps_next(&page));)
        if (!strcmp(p->id, id))
            return true;
    return false;
}

static void add_shelved(opener_list_t *list, const library_shelved_t *e)
{
    if (opener_wanted(list, e->id, e->opens))
        opener_add(list, e->id, e->name, e->names, e->opens, named(e->id, e->size));
}

void s3_apps_openers(opener_list_t *list)
{
    if (!board)
        return;
    const uint8_t *shelf = board->flash.view + (board->flash.pages - 1u) * OS_APP_PAGE;
    uint32_t bytes = library_shelf(shelf);
    library_shelved_t e, best;
    const os_package_t *p;
    for (unsigned page = 0; (p = s3_apps_next(&page));) {
        const char *opens = catalog_opens(p, p->size);
        uint32_t names = os_package_names(p);
        if (shelved(shelf, bytes, p->id, &best) && library_newer(best.version, best.crc, p))
            add_shelved(list, &best);
        else if (opener_wanted(list, p->id, opens))
            opener_add(list, p->id, p->name, names ? (const char *)p + names : NULL, opens,
                       named(p->id, p->size));
    }
    for (uint32_t at = 0; library_shelved(shelf, bytes, &at, &e);)
        if (opener_wanted(list, e.id, e.opens) && !in_flash(e.id) &&
            shelved(shelf, bytes, e.id, &best) && best.id == e.id)
            add_shelved(list, &e);
    opener_missing(list);
}

const char *s3_apps_network(const os_package_t *p, size_t *room)
{
    uint32_t at = os_package_network(p);
    if (!at || at < p->header || at >= p->code)
        return NULL;
    *room = p->code - at;
    return (const char *)p + at;
}

typedef struct {
    const os_package_t *package;
    bool found;
} lookup_t;

static void same_version(void *context, const official_entry_t *e)
{
    lookup_t *l = context;
    l->found |= e->kind == OFFICIAL_APP && e->size == l->package->size && !strcmp(e->id, l->package->id) &&
                !strcmp(e->version, l->package->version);
}

static bool damaged(const os_package_t *p)
{
    return catalog_crc(0, (const uint8_t *)p + 16, p->size - 16) != p->crc;
}

/* Whether whole bytes that are not official only stand in the way of the right
 * ones: the list names this version with others. A version that a list has
 * dropped stays until another one is there. The build's table has no versions,
 * so it cannot tell. */
static bool superseded(const os_package_t *p)
{
    lookup_t l = {.package = p};
    return board->each && board->each(same_version, &l) && l.found;
}

static s3_apps_question_t *question(uint8_t *work)
{
    return (s3_apps_question_t *)(void *)work;
}

/* Asks about a package that is whole and runs here. `sha` is of all of it.
 * Neither is in `work`. */
static s3_apps_open_t ask(const os_package_t *p, const uint8_t sha[32], uint8_t *work)
{
    s3_apps_question_t *q = question(work);
    *q = (s3_apps_question_t){.size = p->size, .titled = titled(p->id)};
    memcpy(q->sha256, sha, sizeof q->sha256);
    memcpy(q->id, p->id, sizeof q->id);
    memcpy(q->version, p->version, sizeof q->version);
    return S3_APPS_ASKS;
}

/* App `f` of the catalog through the gate and into the app window. `copied`:
 * it came from the card just now, so nothing is lost with it. */
static s3_apps_open_t launch(int f, bool copied, uint8_t *work, const os_app_t **app, const os_package_t **package)
{
    if (f < 0 || f >= s->library.catalog.count)
        return S3_APPS_GONE;
    const os_package_t *p = catalog_app(&s->library.catalog, f);
    uint32_t at = s->library.catalog.first[f] * OS_APP_PAGE, size = p->size;
    uint8_t sha[32];
    digest((const uint8_t *)p, size, sha);
    s3_apps_open_t why = official(sha, size, p->id) ? S3_APPS_READY : says(p->id, sha);
    if (why != S3_APPS_READY) {
        /* What the owner allowed stays, also while the switch is off, and so
         * does what the owner is asked about. A copy of other bytes than those
         * that were allowed goes like any other: the next open reads the
         * card's file again, and asks about that one. */
        bool bad = damaged(p);
        s3_apps_open_t refused = refusal(p->id, S3_APPS_FOREIGN); /* While it is there. */
        if (why == S3_APPS_ASKS && !copied && !bad) {
            s3_apps_open_t runs = s3_apps_runs(p);
            return runs ? runs : ask(p, sha, work);
        }
        /* The copy goes, and the next open copies the card's file again. */
        if (bad || (!allowed(sha) && (copied || superseded(p)))) {
            own.writable = true;
            catalog_forget(&s->library.catalog, f);
            own.writable = false;
            restart(s);
            ++changes;
        }
        return why == S3_APPS_ASKS ? refused : why;
    }
    image_t pin = {.size = size};
    for (unsigned i = 0; i < 8; ++i)
        pin.digest[i] = (uint32_t)sha[4 * i] << 24 | (uint32_t)sha[4 * i + 1] << 16 |
                        (uint32_t)sha[4 * i + 2] << 8 | sha[4 * i + 3];
    /* The window is hashed again as it is mapped. */
    *app = board->map(&pin, S3_APPS + at);
    *package = p;
    return *app ? S3_APPS_READY : S3_APPS_GONE;
}

/* Reads the card's file of app `k` to its end and writes nothing.
 * S3_APPS_READY: it may be copied. */
static s3_apps_open_t inspect(int k, const char *id, uint8_t *work)
{
    library_cover_file_t f;
    os_package_t head = {0};
    s3_sha256_t hash;
    uint8_t sha[32];
    uint32_t done = 0, crc = 0;
    if (!library_card_file(&s->library, k, &f))
        return S3_APPS_GONE;
    s3_sha256_begin(&hash);
    card_start(work);
    bool ok = f.size && open_file(f.name);
    while (ok && done < f.size) {
        uint32_t n = f.size - done < CATALOG_SECTOR ? f.size - done : CATALOG_SECTOR, skip = done ? 0 : 16;
        ok = read_file(work, n) == n;
        if (ok && !done) {
            const os_package_t *p = (const os_package_t *)(const void *)work;
            ok = !catalog_check(p, f.size, n) && p->size == f.size && !strcmp(p->id, id);
            memcpy(&head, p, n < sizeof head ? n : sizeof head);
        }
        if (ok) {
            s3_sha256_add(&hash, work, n);
            crc = catalog_crc(crc, work + skip, n - skip);
        }
        done += n;
    }
    card_done();
    if (!ok || crc != head.crc)
        return S3_APPS_GONE;
    s3_sha256_end(&hash, sha);
    if (official(sha, f.size, id))
        return S3_APPS_READY;
    s3_apps_open_t why = s3_apps_runs(&head);
    if (!why)
        why = says(id, sha);
    return why == S3_APPS_ASKS ? ask(&head, sha, work) : why;
}

/* Adds to the question what is in flash of the app. */
static void compare(const os_package_t *p, uint8_t *work)
{
    s3_apps_question_t *q = question(work);
    digest((const uint8_t *)p, p->size, q->installed);
    q->replaces = true;
    q->flash = !s3_apps_runs(p) && (official(q->installed, p->size, p->id) ||
                                    says(p->id, q->installed) == S3_APPS_READY);
}

s3_apps_open_t s3_apps_open_flash(int k, uint8_t *work, const os_app_t **app,
                                  const os_package_t **package)
{
    *app = NULL;
    *package = NULL;
    int f = work && there(k) ? catalog_find(&s->library.catalog, library_app(&s->library, k, "en").id) : -1;
    if (f < 0)
        return S3_APPS_GONE;
    s3_apps_open_t why = s3_apps_runs(catalog_app(&s->library.catalog, f));
    return why ? why : launch(f, false, work, app, package);
}

s3_apps_open_t s3_apps_open(int k, uint8_t *work, const os_app_t **app,
                            const os_package_t **package)
{
    *app = NULL;
    *package = NULL;
    if (!work || !there(k))
        return S3_APPS_GONE;
    library_app_t a = library_app(&s->library, k, "en");
    char id[sizeof ((os_package_t *)0)->id];
    memcpy(id, a.id, sizeof id);
    bool copied = !a.flash;
    int before = -1; /* The page of the version that is there already. */
    const s3_apps_open_t answer = a.flash ? S3_APPS_READY : says(id, NULL);
    if (answer == S3_APPS_ASKS) {
        /* The folder first, so that what is hashed here is what the library
         * copies, and not a file that came since the last look. */
        s3_apps_open_t why = s3_apps_look(work, false) ? S3_APPS_READY : S3_APPS_NO_CARD;
        k = library_find(&s->library, id);
        if (k < 0)
            return S3_APPS_GONE;
        copied = !library_app(&s->library, k, "en").flash;
        int installed = catalog_find(&s->library.catalog, id);
        const os_package_t *p = installed < 0 ? NULL : catalog_app(&s->library.catalog, installed);
        if (copied && !why)
            why = inspect(k, id, work);
        if (copied && why == S3_APPS_ASKS && p)
            compare(p, work);
        if (copied && why == S3_APPS_ASKS)
            return why;
        if (copied && why)
            return p ? launch(installed, false, work, app, package) : why;
        if (p)
            before = s->library.catalog.first[installed];
    } else if (!a.flash) {
        /* The card's version is copied only if an official app
         * has its id and size. */
        library_cover_file_t f;
        uint32_t size = library_card_file(&s->library, k, &f) ? f.size : 0;
        int installed = a.installed ? catalog_find(&s->library.catalog, id) : -1;
        bool copy = named(id, size);
        if (!copy && installed < 0)
            return answer;
        /* The version in flash goes only for one that may start. */
        if (installed >= 0 && (!copy || inspect(k, id, work)))
            return launch(installed, false, work, app, package);
        if (installed >= 0)
            before = s->library.catalog.first[installed];
    }
    int f = -1;
    card_start(work);
    own.writable = true;
    library_open_t why = library_open(&s->library, k, work, &f);
    own.writable = false;
    card_done();
    keep_used();
    ++changes;
    static const s3_apps_open_t reasons[] = {
        [LIBRARY_READY] = S3_APPS_READY, [LIBRARY_NO_CARD] = S3_APPS_NO_CARD,
        [LIBRARY_GONE] = S3_APPS_GONE, [LIBRARY_FULL] = S3_APPS_FULL,
        [LIBRARY_TOO_NEW] = S3_APPS_TOO_NEW, [LIBRARY_TOO_OLD] = S3_APPS_TOO_OLD,
    };
    if (why != LIBRARY_READY)
        return (unsigned)why < sizeof reasons / sizeof *reasons ? reasons[why] : S3_APPS_GONE;
    /* Without room for the card's version, the one before opens. */
    copied &= s->library.catalog.first[f] != before;
    return launch(f, copied, work, app, package);
}

s3_apps_open_t s3_apps_install(const uint8_t *bytes, uint32_t size)
{
    const os_package_t *p = (const os_package_t *)(const void *)bytes;
    if (!bytes || size < sizeof *p || !ready())
        return S3_APPS_GONE;
    uint8_t sha[32];
    digest(bytes, size, sha);
    if (!memchr(p->id, 0, sizeof p->id))
        return S3_APPS_FOREIGN;
    s3_apps_open_t may = official(sha, size, p->id) ? S3_APPS_READY : says(p->id, sha);
    if (may != S3_APPS_READY)
        return may;
    uint32_t most;
    const char *why;
    bool room = catalog_room(&s->library.catalog, catalog_pages(p), &most) >= 0;
    own.writable = true;
    int f = catalog_install(&s->library.catalog, p, size, &why);
    own.writable = false;
    restart(s);
    ++changes;
    return f >= 0 ? S3_APPS_READY : room ? S3_APPS_GONE : S3_APPS_FULL;
}

bool s3_apps_remove(const char *id)
{
    if (!board)
        return false;
    catalog_t c = pages();
    own.writable = true;
    catalog_scan(&c);
    int i = catalog_find(&c, id);
    if (i >= 0)
        catalog_forget(&c, i);
    own.writable = false;
    s = NULL;
    ++changes;
    catalog_scan(&c);
    return catalog_find(&c, id) < 0;
}

s3_apps_open_t s3_apps_runs(const os_package_t *head)
{
    return head->api > SUMIOS_API || head->needs > table ? S3_APPS_TOO_NEW :
           head->api < SUMIOS_API ? S3_APPS_TOO_OLD : S3_APPS_READY;
}

uint32_t s3_apps_room(void)
{
    uint32_t most = 0;
    if (ready())
        catalog_room(&s->library.catalog, LIBRARY_PAGES_MAX + 1, &most);
    return most * OS_APP_PAGE;
}

s3_apps_open_t s3_apps_add_begin(s3_apps_add_t *a, const char *id, uint32_t size)
{
    if (!ready() || !size || size > CATALOG_PAGES_MAX * OS_APP_PAGE)
        return S3_APPS_GONE;
    if (!named(id, size))
        return S3_APPS_FOREIGN;
    if (own.data)
        return S3_APPS_FULL;
    uint32_t most;
    int page = catalog_room(&s->library.catalog, (size + OS_APP_PAGE - 1) / OS_APP_PAGE, &most);
    if (page < 0)
        return S3_APPS_FULL;
    catalog_write_start(&a->writer, (uint32_t)page, size);
    s3_sha256_begin(&a->hash);
    return S3_APPS_READY;
}

s3_apps_open_t s3_apps_add_start(s3_apps_add_t *a, const os_package_t *head, uint32_t have, uint32_t size)
{
    if (!ready() || catalog_check(head, size, have) || head->size != size)
        return S3_APPS_GONE;
    if (!named(head->id, size))
        return S3_APPS_FOREIGN;
    s3_apps_open_t runs = s3_apps_runs(head);
    return runs ? runs : s3_apps_add_begin(a, head->id, size);
}

bool s3_apps_add(s3_apps_add_t *a, const void *bytes, uint32_t n)
{
    catalog_t c = pages();
    if (own.data)
        return false;
    s3_sha256_add(&a->hash, bytes, n);
    own.writable = true;
    bool ok = !catalog_write(&c, &a->writer, bytes, n);
    own.writable = false;
    return ok;
}

s3_apps_open_t s3_apps_add_end(s3_apps_add_t *a)
{
    uint8_t sha[32];
    s3_sha256_end(&a->hash, sha);
    if (!ready() || own.data)
        return S3_APPS_GONE;
    const os_package_t *p = (const os_package_t *)(const void *)(board->flash.view + a->writer.at);
    if (!official(sha, a->writer.size, p->id))
        return S3_APPS_FOREIGN;
    own.writable = true;
    bool ok = !catalog_write_end(&s->library.catalog, &a->writer) &&
              catalog_keep(&s->library.catalog, a->writer.at / OS_APP_PAGE) >= 0;
    own.writable = false;
    restart(s);
    ++changes;
    return ok ? S3_APPS_READY : S3_APPS_GONE;
}

/* --- Data for the open app --- */

enum {
    SECTORS = OS_APP_PAGE / CATALOG_SECTOR, /* Of a page. */
    ZEROS = 16,                             /* After each piece. */
};
_Static_assert((int)OS_FLASH_STEP == (int)CATALOG_SECTOR, "one call, one sector");

static unsigned sectors(uint32_t size)
{
    return (size + ZEROS + CATALOG_SECTOR - 1) / CATALOG_SECTOR;
}

/* The pages that nobody has: no app, not the guest, not the shelf and no
 * piece. Found in flash each time, as the list has no memory now. */
static void find_vacant(bool vacant[LIBRARY_PAGES_MAX])
{
    const unsigned shelf = board->flash.pages - 1u;
    unsigned page = own.taken, at = own.taken;
    const os_package_t *p;
    memset(vacant, 0, LIBRARY_PAGES_MAX);
    do {
        p = s3_apps_next(&page);
        unsigned to = p ? (unsigned)(((const uint8_t *)p - board->flash.view) / OS_APP_PAGE) : shelf;
        for (; at < to && at < shelf; ++at)
            vacant[at] = !(own.data >> at & 1);
        at = page;
    } while (p);
}

/* The sectors in a row that a piece can have from this one on. It lies in a
 * vacant page, or behind the last piece. */
static unsigned reach(const bool vacant[LIBRARY_PAGES_MAX], unsigned sector)
{
    unsigned n = (SECTORS - sector % SECTORS) % SECTORS;
    for (unsigned page = (sector + SECTORS - 1) / SECTORS; page < board->flash.pages && vacant[page]; ++page)
        n += SECTORS;
    return n;
}

static void lend(unsigned sector, unsigned count)
{
    for (unsigned page = sector / SECTORS; page * SECTORS < sector + count; ++page)
        own.data |= UINT64_C(1) << page;
}

/* An unfinished piece goes, and the next one starts in its place. The first of
 * its pages stays lent when the piece before ends in it. */
static void give_up(void)
{
    unsigned end = own.done ? own.sector + sectors(own.size) : 0;
    for (unsigned page = (own.sector + SECTORS - 1u) / SECTORS; page * SECTORS < end; ++page)
        own.data &= ~(UINT64_C(1) << page);
    own.size = own.done = 0;
}

uint32_t s3_apps_data_room(uint32_t *longest)
{
    bool vacant[LIBRARY_PAGES_MAX];
    *longest = 0;
    if (!board)
        return 0;
    find_vacant(vacant);
    const unsigned behind = own.done ? own.sector + sectors(own.size) : own.sector;
    unsigned most = behind ? reach(vacant, behind) : 0, all = (SECTORS - behind % SECTORS) % SECTORS;
    for (unsigned page = 0; page < board->flash.pages; ++page) {
        unsigned n = vacant[page] ? reach(vacant, page * SECTORS) : 0;
        all += vacant[page] ? SECTORS : 0;
        most = n > most ? n : most;
    }
    if (!most)
        return 0;
    *longest = most * CATALOG_SECTOR - ZEROS;
    return all * CATALOG_SECTOR - ZEROS;
}

bool s3_apps_data_start(uint32_t size)
{
    uint32_t longest;
    give_up();
    s3_apps_data_room(&longest);
    if (size > longest)
        return false;
    own.size = size;
    return size;
}

static bool zeros_at(uint32_t at, uint32_t n)
{
    while (n--)
        if (board->flash.view[at++])
            return false;
    return true;
}

/* Whether a piece of this size that begins with these bytes is there already. */
static bool begins(unsigned sector, const void *bytes, uint32_t n)
{
    uint32_t at = sector * CATALOG_SECTOR;
    return !memcmp(board->flash.view + at, bytes, n) && zeros_at(at + own.size, ZEROS);
}

/* The sector for a piece with these first bytes, or -1. A page on the web comes
 * back with the same scripts, so they may still be there from the last
 * time. That is looked up in the vacant pages themselves: nearly all of their
 * sectors differ in the first word, and there are 704 at most. Otherwise the
 * piece goes behind the last one. The first one goes to any place that has the
 * room, so that all pages wear alike, and one that does not fit behind
 * the last to the next place after that. */
static int choose(const void *bytes, uint32_t n)
{
    bool vacant[LIBRARY_PAGES_MAX];
    const unsigned need = sectors(own.size), behind = own.sector, pages = board->flash.pages;
    find_vacant(vacant);
    const bool fits = behind && reach(vacant, behind) >= need;
    if (fits && begins(behind, bytes, n))
        return (int)behind;
    unsigned places = 0;
    for (unsigned page = 0; page < pages; ++page) {
        const unsigned room = vacant[page] ? reach(vacant, page * SECTORS) : 0;
        places += room >= need;
        for (unsigned k = 0; k < SECTORS && room >= need + k; ++k)
            if (begins(page * SECTORS + k, bytes, n))
                return (int)(page * SECTORS + k);
    }
    if (fits)
        return (int)behind;
    unsigned skip = places && !behind && board->random ? board->random() % places : 0;
    for (unsigned k = 0; k < pages; ++k) {
        const unsigned page = (behind / SECTORS + k) % pages;
        if (vacant[page] && reach(vacant, page * SECTORS) >= need && !skip--)
            return (int)(page * SECTORS);
    }
    return -1;
}

/* A sector with `n` bytes and `more` zeros after them. One that has them already
 * stays as it is, which needs no note of what was written before. */
static bool put(uint32_t at, const uint8_t *bytes, uint32_t n, uint32_t more)
{
    if (!memcmp(board->flash.view + at, bytes, n) && zeros_at(at + n, more))
        return true;
    const uint32_t first = at % OS_APP_PAGE ? 0 : n < 4 ? n : 4; /* See apps.h. */
    own.writable = true;
    bool ok = s3_apps_erase(at, CATALOG_SECTOR) && s3_apps_write(at, bytes, first) &&
              s3_apps_write(at + first, bytes + first, n - first) && s3_apps_write(at + n, zeros, more);
    own.writable = false;
    return ok;
}

const void *s3_apps_data_add(const void *bytes, uint32_t n)
{
    static const uint32_t magic = OS_PACKAGE_MAGIC;
    const uint32_t left = own.size - own.done * CATALOG_SECTOR;
    int sector = own.sector;
    bool ok = board && bytes && own.size && n == (left < CATALOG_SECTOR ? left : CATALOG_SECTOR);
    if (ok && !own.done) {
        sector = choose(bytes, n);
        ok = sector >= 0;
    }
    const uint32_t start = (uint32_t)sector * CATALOG_SECTOR, at = start + own.done * CATALOG_SECTOR;
    if (!ok || (!(at % OS_APP_PAGE) && n >= sizeof magic && !memcmp(bytes, &magic, sizeof magic))) {
        give_up();
        return NULL;
    }
    own.sector = (unsigned)sector & 1023;
    lend(own.sector, sectors(own.size));
    /* Zeros that do not fit behind the last byte start the next sector. */
    const uint32_t more = n < left ? 0 : ZEROS, here = CATALOG_SECTOR - n < more ? CATALOG_SECTOR - n : more;
    if (!put(at, bytes, n, here) || (here < more && !put(at + CATALOG_SECTOR, bytes, 0, more - here))) {
        /* This place is no good, so its pages stay out of the way. */
        own.size = own.sector = own.done = 0;
        return NULL;
    }
    ++own.done;
    if (n == left) {
        own.sector += sectors(own.size);
        own.size = own.done = 0;
    }
    return board->flash.view + start;
}

void s3_apps_data_end(void)
{
    own.data = own.size = own.done = own.sector = 0;
}
