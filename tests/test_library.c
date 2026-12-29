#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flash.h"
#include "system/library.h"

/* The card: one folder in memory. Taking the card out keeps its files. */
enum { FILES_MAX = 512, NAME = 80 };

typedef struct {
    char name[NAME];
    uint8_t *data;
    uint32_t size, changed;
    bool folder, unreadable;
    long opened; /* Times it was opened. */
} file_t;

static file_t files[FILES_MAX];
static int file_count, listed;
static bool card = true;
static const file_t *opened;
static uint32_t offset;
static long folder_calls, opens, reads_left = -1; /* The card goes after that many reads. */

static bool folder(void)
{
    folder_calls++;
    listed = 0;
    return card;
}

static int next(library_file_t *f)
{
    if (!card)
        return -1;
    if (listed == file_count)
        return 0;
    const file_t *x = &files[listed++];
    *f = (library_file_t){x->name, x->size, x->changed, x->folder};
    return 1;
}

static bool open_file(const char *name)
{
    opens++;
    opened = NULL;
    for (int i = 0; card && i < file_count; i++)
        if (!strcmp(files[i].name, name) && !files[i].folder && !files[i].unreadable)
            opened = &files[i];
    if (opened)
        files[opened - files].opened++;
    offset = 0;
    return opened;
}

static uint32_t read_file(void *to, uint32_t size)
{
    if (!reads_left)
        card = false;
    reads_left -= reads_left > 0;
    if (!card || !opened)
        return 0;
    uint32_t n = opened->size - offset < size ? opened->size - offset : size;
    memcpy(to, opened->data + offset, n);
    offset += n;
    return n;
}

static void close_file(void)
{
    CHECK(opened);
    opened = NULL;
}

static file_t *find_file(const char *name)
{
    for (int i = 0; i < file_count; i++)
        if (!strcmp(files[i].name, name))
            return &files[i];
    return NULL;
}

static uint32_t clock_s = 1000;

/* Puts a copy of `data` on the card, in place of a file of that name. */
static void put_file(const char *name, const uint8_t *data, uint32_t size)
{
    file_t *f = find_file(name);
    if (!f) {
        f = &files[file_count++];
        snprintf(f->name, sizeof f->name, "%s", name);
    }
    free(f->data);
    f->data = malloc(size ? size : 1);
    memcpy(f->data, data, size);
    f->size = size;
    f->changed = clock_s += 2;
    f->folder = f->unreadable = false;
}

static void remove_file(const char *name)
{
    file_t *f = find_file(name);
    free(f->data);
    *f = files[--file_count];
    files[file_count] = (file_t){0};
}

static void empty_card(void)
{
    while (file_count)
        remove_file(files[0].name);
    card = true;
    reads_left = -1;
}

static uint8_t package_room[CATALOG_PAGES_MAX * OS_APP_PAGE];

/* A package for the card or flash, in a buffer that the next call reuses. */
static const uint8_t *package(const char *id, const char *version, uint32_t size, uint8_t fill)
{
    make(package_room, id, version, size, fill);
    return package_room;
}

static void put_package(const char *name, const char *id, const char *version, uint32_t size,
                        uint8_t fill)
{
    put_file(name, package(id, version, size, fill), size);
}

/* --- The library --- */

static library_t lib;
static long worked, worked_done; /* Calls of `working` with an id, and the bytes of the last. */
static long idle;                /* Calls without one. */

/* The list names the app being copied, as the screens show it. */
static void working(const char *id, uint32_t done, uint32_t size)
{
    CHECK(done <= size);
    worked += id != NULL;
    idle += id == NULL;
    worked_done = id ? (long)done : worked_done;
    if (id) {
        int i = library_find(&lib, id);
        CHECK(i >= 0 && !strcmp(library_app(&lib, i, "en").id, id));
    }
}
static uint8_t work[LIBRARY_WORK];
static uint16_t pages = FLASH_PAGES;

/* Starts the device again from what flash holds. The order of use is kept, as the device keeps it
 * in its settings. */
static void start(void)
{
    uint8_t used[LIBRARY_PAGES_MAX];
    memcpy(used, lib.used, sizeof used);
    lib = (library_t){
        .catalog = {.flash = flash, .pages = pages, .erase = flash_erase, .write = flash_write},
        .folder = folder,
        .next = next,
        .open = open_file,
        .read = read_file,
        .close = close_file,
        .working = working,
        .api_min = 1,
        .api_max = 2,
        .table = 50,
    };
    memcpy(lib.used, used, sizeof used);
    library_start(&lib);
}

/* An erased partition of `n` pages and an empty card. */
static void fresh(uint16_t n)
{
    pages = n;
    memset(flash, 0xff, n * OS_APP_PAGE);
    memset(lib.used, 0, sizeof lib.used);
    empty_card();
    power(-1);
    start();
}

/* Installs a package in flash that is nowhere else, as the official apps are. */
static void install(const uint8_t *p)
{
    const char *why;
    CHECK(catalog_install(&lib.catalog, p, ((const os_package_t *)(const void *)p)->size, &why) >=
          0);
    start();
}

/* Looks at the folder until every new file is read, LIBRARY_NEW_MAX at a time. */
static bool look(void)
{
    bool ok;
    int n = 0;
    do
        ok = library_refresh(&lib, work);
    while (ok && lib.more && ++n < 100);
    CHECK(!lib.more);
    return ok;
}

static int entry_of(const char *id)
{
    int found = -1;
    for (int i = 0; i < library_count(&lib); i++)
        if (!strcmp(library_app(&lib, i, "en").id, id))
            found = i;
    CHECK_EQ(library_find(&lib, id), found);
    return found;
}

static const os_package_t *in_flash(const char *id)
{
    int i = catalog_find(&lib.catalog, id);
    return i < 0 ? NULL : catalog_app(&lib.catalog, i);
}

static library_open_t open_app(const char *id)
{
    int i = entry_of(id), index = -1;
    CHECK(i >= 0);
    if (i < 0)
        return LIBRARY_GONE;
    library_open_t why = library_open(&lib, i, work, &index);
    if (why == LIBRARY_READY)
        CHECK(!strcmp(catalog_app(&lib.catalog, index)->id, id));
    return why;
}

/* What changed in flash and on the card during `f`. */
static long writes_of(library_open_t (*f)(const char *), const char *id, library_open_t *why)
{
    long before = steps, calls = folder_calls + opens;
    *why = f(id);
    return (steps - before) + (folder_calls + opens - calls);
}

static bool on_card(const os_package_t *p)
{
    for (int i = 0; i < file_count; i++)
        if (!files[i].folder && files[i].size == p->size && !memcmp(files[i].data, p, p->size))
            return true;
    return false;
}

static void all_intact(void)
{
    for (int i = 0; i < lib.catalog.count; i++)
        CHECK(intact(&lib.catalog, i));
}

/* The list is ordered by id, has each id once, and every app in flash. */
static void list_sane(void)
{
    for (int i = 1; i < library_count(&lib); i++)
        CHECK(strcmp(library_app(&lib, i - 1, "en").id, library_app(&lib, i, "en").id) < 0);
    for (int i = 0; i < lib.catalog.count; i++)
        CHECK(entry_of(catalog_app(&lib.catalog, i)->id) >= 0);
}

/* --- Tests --- */

static void basics(void)
{
    fresh(13);
    install(package("only", "1.0.0", 3000, 1));
    put_package("alpha.app", "alpha", "1.0.0", 9000, 2);
    put_package("BETA.APP", "beta", "1.0.0", OS_APP_PAGE + 100, 3);
    put_package("notes.txt", "gamma", "1.0.0", 3000, 4);
    put_package("a-name-that-is-longer-than-sixty-three-bytes-which-is-too-long.app", "delta",
                "1.0.0", 3000, 5);
    put_package("folder.app", "epsilon", "1.0.0", 3000, 6);
    find_file("folder.app")->folder = true;
    put_package(".app", "zeta", "1.0.0", 3000, 7);
    CHECK_EQ(library_count(&lib), 1);

    CHECK(look());
    CHECK_EQ(library_count(&lib), 3);
    library_app_t a = library_app(&lib, 0, "pl");
    CHECK(!strcmp(a.id, "alpha") && !strcmp(a.name, "Nazwa") && !strcmp(a.english, "Name"));
    CHECK(a.icon && a.icon[0] == (GFX_PATH_MOVE << 6 | 1) && a.group == OS_GROUP_GAMES && !a.flash);
    CHECK(!strcmp(library_app(&lib, 0, "fr").name, "Name"));
    CHECK(!strcmp(library_app(&lib, 1, "en").id, "beta"));
    CHECK(library_app(&lib, 2, "en").flash && library_app(&lib, 2, "en").installed && !a.installed);

    /* Nothing changed: the folder is read and nothing else. */
    long before = steps;
    opens = 0;
    CHECK(look());
    CHECK_EQ(steps, before);
    CHECK_EQ(opens, 0);

    /* Without the card the shelf stays, and so does the list after a restart. */
    card = false;
    CHECK(!library_refresh(&lib, work));
    start();
    CHECK_EQ(library_count(&lib), 3);
    CHECK_EQ(open_app("beta"), LIBRARY_NO_CARD);
    library_open_t why;
    CHECK_EQ(writes_of(open_app, "only", &why), 0);
    CHECK_EQ(why, LIBRARY_READY);
    card = true;

    erases = 0;
    worked = 0;
    CHECK_EQ(open_app("alpha"), LIBRARY_READY);
    CHECK_EQ(erases, 3); /* Only the sectors of its 9000 bytes. */
    CHECK_EQ(worked, 3);
    CHECK_EQ(worked_done, 9000);
    CHECK(library_app(&lib, entry_of("alpha"), "en").flash);
    CHECK(on_card(in_flash("alpha")));
    CHECK_EQ(writes_of(open_app, "alpha", &why), 0); /* In flash: no flash, no card. */
    CHECK_EQ(why, LIBRARY_READY);
    CHECK_EQ(open_app("beta"), LIBRARY_READY);
    CHECK_EQ(lib.catalog.count, 3);
    all_intact();

    /* A file that went away, with and without a copy in flash. */
    remove_file("BETA.APP");
    put_package("late.app", "late", "1.0.0", 3000, 8);
    CHECK(look());
    remove_file("late.app");
    CHECK_EQ(open_app("late"), LIBRARY_GONE);
    CHECK_EQ(open_app("beta"), LIBRARY_READY);
}

/* The card wins when it has a newer version or another build of the same one. */
static void versions(void)
{
    library_open_t why;
    fresh(13);
    put_package("alpha.app", "alpha", "1.0.0", 9000, 1);
    CHECK(look());
    CHECK_EQ(open_app("alpha"), LIBRARY_READY);
    uint32_t first = in_flash("alpha")->crc;

    put_package("alpha.app", "alpha", "1.1.0", 20000, 2);
    CHECK(look());
    CHECK(!library_app(&lib, entry_of("alpha"), "en").flash);
    CHECK(library_app(&lib, entry_of("alpha"), "en").installed);
    CHECK_EQ(open_app("alpha"), LIBRARY_READY);
    CHECK(!strcmp(in_flash("alpha")->version, "1.1.0"));
    CHECK_EQ(lib.catalog.count, 1);

    put_package("alpha.app", "alpha", "1.1.0", 20000, 3);
    CHECK(look());
    CHECK_EQ(open_app("alpha"), LIBRARY_READY);
    CHECK(on_card(in_flash("alpha")));

    /* An older one on the card, also next to a newer one: flash opens without the card. */
    put_package("old.app", "alpha", "1.0.0", 9000, 1);
    CHECK(look());
    put_package("alpha.app", "alpha", "0.9.0", 9000, 4);
    CHECK(look());
    CHECK(library_app(&lib, entry_of("alpha"), "en").flash);
    CHECK_EQ(writes_of(open_app, "alpha", &why), 0);
    CHECK_EQ(why, LIBRARY_READY);
    CHECK(in_flash("alpha")->crc != first);

    /* A newer one that this system cannot run: the one in flash opens. */
    uint8_t *p = (uint8_t *)package("alpha", "2.0.0", 9000, 5);
    ((os_package_t *)(void *)p)->api = 3;
    seal(p);
    put_file("alpha.app", p, 9000);
    CHECK(look());
    CHECK_EQ(open_app("alpha"), LIBRARY_READY);
    CHECK(!strcmp(in_flash("alpha")->version, "1.1.0"));

    struct {
        uint16_t api, needs;
        library_open_t why;
    } cannot[] = {{3, 1, LIBRARY_TOO_NEW}, {2, 51, LIBRARY_TOO_NEW}, {0, 1, LIBRARY_TOO_OLD}};
    for (size_t i = 0; i < sizeof cannot / sizeof *cannot; i++) {
        p = (uint8_t *)package("beta", "1.0.0", 9000, 6);
        ((os_package_t *)(void *)p)->api = cannot[i].api;
        ((os_package_t *)(void *)p)->needs = cannot[i].needs;
        seal(p);
        put_file("beta.app", p, 9000);
        CHECK(look());
        CHECK_EQ(open_app("beta"), cannot[i].why);
        CHECK(!in_flash("beta"));
    }
}

/* Room is made from the apps used longest ago, and the order survives a restart. */
static void order(void)
{
    char name[16], id[8];
    fresh(9); /* Eight pages for apps. */
    for (int i = 0; i < 10; i++) {
        snprintf(name, sizeof name, "%c.app", 'a' + i);
        snprintf(id, sizeof id, "%c", 'a' + i);
        put_package(name, id, "1.0.0", 5000, (uint8_t)i);
    }
    CHECK(look());
    for (int i = 0; i < 8; i++) {
        snprintf(id, sizeof id, "%c", 'a' + i);
        CHECK_EQ(open_app(id), LIBRARY_READY);
    }
    CHECK_EQ(open_app("a"), LIBRARY_READY);
    CHECK(lib.used_changed);
    lib.used_changed = false;
    CHECK_EQ(open_app("a"), LIBRARY_READY);
    CHECK(!lib.used_changed);
    CHECK_EQ(open_app("i"), LIBRARY_READY);
    CHECK(!in_flash("b") && in_flash("a"));
    start();
    CHECK(look());
    CHECK_EQ(open_app("j"), LIBRARY_READY);
    CHECK(!in_flash("c") && in_flash("a"));

    /* Pages now hold a i j d e f g h. Of four in a row, d e f g were used longest ago. */
    put_package("big.app", "big", "1.0.0", 3 * OS_APP_PAGE + 10, 9);
    CHECK(look());
    CHECK_EQ(open_app("big"), LIBRARY_READY);
    CHECK(in_flash("a") && in_flash("i") && in_flash("j") && in_flash("h"));
    CHECK_EQ(lib.catalog.count, 5);

    /* Apps that are nowhere else stay, and then there is no room. */
    fresh(4);
    for (int i = 0; i < 3; i++) {
        snprintf(id, sizeof id, "only-%d", i);
        install(package(id, "1.0.0", 3000, 1));
    }
    put_package("a.app", "a", "1.0.0", 3000, 2);
    CHECK(look());
    CHECK_EQ(open_app("a"), LIBRARY_FULL);
    CHECK_EQ(lib.catalog.count, 3);
}

/* Every kind of broken package on the card is left out, and the shelf is not made again for it. */
static void broken(void)
{
    static const struct {
        size_t at, bytes;
        uint32_t value;
    } damage[] = {
        {offsetof(os_package_t, magic), 4, 0},
        {offsetof(os_package_t, format), 2, 2},
        {offsetof(os_package_t, header), 2, 64},
        {offsetof(os_package_t, size), 4, 5 * OS_APP_PAGE},
        {offsetof(os_package_t, code), 4, 162},
        {offsetof(os_package_t, code_end), 4, 3004},
        {offsetof(os_package_t, app), 4, OS_APP_DATA + 140},
        {offsetof(os_package_t, app), 4, OS_APP_DATA + 113},
        {offsetof(os_package_t, icon), 4, 150},
        {offsetof(os_package_t, icon), 4, 50},
        {offsetof(os_package_t, id), 1, 'A'},
        {offsetof(os_package_t, id), 1, 0},
        {offsetof(os_package_t, names), 4, 160},
    };
    char name[16];
    fresh(13);
    for (size_t i = 0; i < sizeof damage / sizeof *damage; i++) {
        uint8_t *p = (uint8_t *)package("broken", "1.0.0", 3000, 1);
        memcpy(p + damage[i].at, &damage[i].value, damage[i].bytes);
        snprintf(name, sizeof name, "%zu.app", i);
        put_file(name, p, 3000);
    }
    put_file("short.app", package("short", "1.0.0", 3000, 1), 2999);
    put_file("long.app", package("long", "1.0.0", 3000, 1), 3001);
    put_file("empty.app", package("empty", "1.0.0", 3000, 1), 0);
    put_file("tiny.app", package("tiny", "1.0.0", 3000, 1), 50);
    CHECK(look());
    CHECK_EQ(library_count(&lib), 0);
    long before = steps;
    CHECK(look());
    CHECK_EQ(steps, before);

    /* A body that does not match its checksum is found only when it is copied. */
    uint8_t *p = (uint8_t *)package("damaged", "1.0.0", 9000, 1);
    p[5000] ^= 1;
    put_file("damaged.app", p, 9000);
    CHECK(look());
    CHECK_EQ(library_count(&lib), 1);
    CHECK_EQ(open_app("damaged"), LIBRARY_GONE);
    CHECK(!in_flash("damaged"));
}

/* A file replaced with one of the same size and time, which the shelf cannot notice. */
static void behind(void)
{
    fresh(13);
    put_package("alpha.app", "alpha", "1.0.0", 9000, 1);
    CHECK(look());
    file_t *f = find_file("alpha.app");
    make(f->data, "alpha", "1.0.0", 9000, 2);
    CHECK_EQ(open_app("alpha"), LIBRARY_READY);
    CHECK(on_card(in_flash("alpha")));
}

/* Keep every icon when they fit. Make room for more apps before leaving any out. */
static void many(void)
{
    static uint8_t p[2000];
    char name[16], id[16];
    fresh(13);
    for (int i = 0; i < 250; i++) {
        /* A 152-byte icon: a move, 73 lines, the end. */
        make(p, "x", "1.0.0", sizeof p, 1);
        os_package_t *h = (os_package_t *)(void *)p;
        h->icon = 136;
        h->app = OS_APP_DATA + 288;
        h->code = 312;
        p[136] = GFX_PATH_MOVE << 6 | 1;
        p[139] = GFX_PATH_LINE << 6 | 63;
        p[266] = GFX_PATH_LINE << 6 | 10;
        p[287] = GFX_PATH_END;
        snprintf(h->id, sizeof h->id, "app-%03d", i);
        seal(p);
        snprintf(name, sizeof name, "app-%03d.app", i);
        put_file(name, p, sizeof p);
        if (i == 199) {
            CHECK(look());
            CHECK_EQ(library_count(&lib), 200);
            CHECK_EQ(catalog_icon_size(h), 152);
            for (int j = 0; j < library_count(&lib); j++)
                CHECK(library_app(&lib, j, "en").icon);
        }
    }
    CHECK(look());
    CHECK_EQ(library_count(&lib), 250);
    int icons = 0;
    for (int i = 0; i < library_count(&lib); i++)
        icons += library_app(&lib, i, "en").icon != NULL;
    CHECK(icons > 200 && icons < 250);
    empty_card();
    for (int i = 0; i < 450; i++) {
        snprintf(name, sizeof name, "small-%03d.app", i);
        snprintf(id, sizeof id, "small-%03d", i);
        put_package(name, id, "1.0.0", 1000, 1);
    }
    CHECK(look());
    CHECK_EQ(library_count(&lib), LIBRARY_SHELF_MAX);
    list_sane();
    CHECK_EQ(open_app(library_app(&lib, 0, "en").id), LIBRARY_READY);
}

/* Cuts the power at every step of a copy that makes room and replaces a version, and of making the
 * shelf. Started again, every app is whole, the one that is nowhere else is there, and the app
 * that was being copied is there in the old version or the new one. */
static void cutting(void)
{
    long total[2] = {0};
    for (int what = 0; what < 2; what++) {
        for (long cut = 0;; cut++) {
            fresh(5);
            install(package("only", "1.0.0", 3000, 1));
            put_package("alpha.app", "alpha", "1.0.0", 9000, 2);
            put_package("beta.app", "beta", "1.0.0", OS_APP_PAGE + 3000, 3);
            for (int i = 0; i < 5; i++) {
                char name[16];
                snprintf(name, sizeof name, "%d.app", i);
                put_package(name, "other", "0.1.0", 1000 + 500 * i, (uint8_t)i);
            }
            CHECK(look());
            CHECK_EQ(open_app("alpha"), LIBRARY_READY);
            CHECK_EQ(open_app("beta"), LIBRARY_READY); /* Flash is full now. */
            put_package("alpha.app", "alpha", "1.1.0", 12000, 4);
            put_package("new.app", "new", "1.0.0", 2000, 5);
            if (what == 0)
                CHECK(look());
            power(cut);
            if (what)
                library_refresh(&lib, work);
            else
                open_app("alpha");
            bool done = !dead;
            long used = steps;
            power(-1);
            start();
            all_intact();
            const os_package_t *alpha = in_flash("alpha");
            bool ok = in_flash("only") && alpha;
            if (what == 0 && done)
                ok = ok && !strcmp(alpha->version, "1.1.0");
            CHECK(ok);
            if (lib.shelf) {
                CHECK(what == 0 || done);
                CHECK(entry_of("new") >= 0);
            }
            CHECK(look());
            CHECK(entry_of("new") >= 0 && entry_of("other") >= 0);
            list_sane();
            if (!ok || done) {
                total[what] = used;
                break;
            }
        }
    }
    CHECK(total[0] > 50 && total[1] > 2);
}

/* A name of LIBRARY_NAME_MAX bytes counts, a longer one does not. */
static void long_names(void)
{
    char name[LIBRARY_NAME_MAX + 2];
    fresh(13);
    memset(name, 'n', sizeof name);
    memcpy(name + LIBRARY_NAME_MAX - 4, ".app", 5);
    put_package(name, "longest", "1.0.0", 3000, 1);
    memset(name, 'm', sizeof name);
    memcpy(name + LIBRARY_NAME_MAX - 3, ".app", 5);
    put_package(name, "too-long", "1.0.0", 3000, 2);
    CHECK(look());
    CHECK_EQ(library_count(&lib), 1);
    CHECK_EQ(open_app("longest"), LIBRARY_READY);
}

/* A copy in flash whose file was replaced by one of the same size and time, which the shelf
 * cannot tell apart, exists nowhere else now and is not evicted. */
static void replaced(void)
{
    fresh(4); /* Three pages for apps. */
    install(package("only", "1.0.0", 3000, 1));
    put_package("a.app", "a", "1.0.0", 3000, 2);
    put_package("b.app", "b", "1.0.0", 3000, 3);
    put_package("c.app", "c", "1.0.0", 3000, 4);
    CHECK(look());
    CHECK_EQ(open_app("a"), LIBRARY_READY);
    CHECK_EQ(open_app("b"), LIBRARY_READY);

    /* Another build of a, then one of b with another body but the same header. */
    file_t *f = find_file("a.app");
    uint32_t changed = f->changed;
    put_package("a.app", "a", "1.0.0", 3000, 5);
    f->changed = changed;
    f = find_file("b.app");
    f->data[2000] ^= 1;
    CHECK(look());
    long before = opens;
    CHECK_EQ(open_app("c"), LIBRARY_FULL);
    CHECK_EQ(opens - before, 2); /* Each was read again. */
    CHECK(in_flash("a") && in_flash("b"));
    all_intact();

    /* b as it was: after a start it may go. */
    f->data[2000] ^= 1;
    start();
    CHECK_EQ(open_app("c"), LIBRARY_READY);
    CHECK(in_flash("a") && !in_flash("b") && in_flash("c"));
}

/* Free pages come before an app that was never opened, though its exact copy is on the card, as
 * on the first start of a version that kept no order of use. */
static void free_first(void)
{
    fresh(13);
    const uint8_t *p = package("alpha", "1.0.0", 3000, 1);
    put_file("alpha.app", p, 3000);
    install(p);
    put_package("beta.app", "beta", "1.0.0", OS_APP_PAGE + 3000, 2);
    CHECK(look());
    CHECK(lib.copy[catalog_find(&lib.catalog, "alpha")]);
    CHECK_EQ(lib.catalog.first[catalog_find(&lib.catalog, "alpha")], 0);
    CHECK_EQ(open_app("beta"), LIBRARY_READY);
    CHECK(in_flash("alpha") && in_flash("beta"));
    CHECK_EQ(lib.catalog.first[catalog_find(&lib.catalog, "beta")], 1);
}

/* An app that is read again to make room is read once, however often the room is looked for, and
 * the watchdog hears of each sector. */
static void checked_once(void)
{
    fresh(5); /* Four pages for apps. */
    install(package("only", "1.0.0", 3000, 1));
    put_package("a.app", "a", "1.0.0", 9000, 2);
    put_package("b.app", "b", "1.0.0", 9000, 3);
    put_package("c.app", "c", "1.0.0", 9000, 4);
    put_package("d.app", "d", "1.0.0", OS_APP_PAGE + 1000, 5);
    CHECK(look());
    CHECK_EQ(open_app("a"), LIBRARY_READY);
    CHECK_EQ(open_app("b"), LIBRARY_READY);
    CHECK_EQ(open_app("c"), LIBRARY_READY);
    file_t *a = find_file("a.app");
    make(a->data, "a", "1.0.0", 9000, 6); /* Same name, size and time. */

    /* The pages of a and b come first, a is not on the card as it is, so b and c go. */
    long b_before = find_file("b.app")->opened, idle_before = idle;
    CHECK_EQ(open_app("d"), LIBRARY_READY);
    CHECK_EQ(find_file("b.app")->opened - b_before, 1);
    CHECK(idle - idle_before >= 3 + 3); /* The sectors of a and b. */
    CHECK(in_flash("a") && !in_flash("b") && !in_flash("c") && in_flash("d"));
    all_intact();
}

/* A file that cannot be read is left out until it can, without the rest, and the shelf is not
 * written again for it. */
static void unreadable(void)
{
    fresh(13);
    put_package("a.app", "a", "1.0.0", 3000, 1);
    put_package("u.app", "u", "1.0.0", 3000, 2);
    put_package("z.app", "z", "1.0.0", 3000, 3);
    find_file("u.app")->unreadable = true;
    CHECK(look());
    CHECK(entry_of("a") >= 0 && entry_of("u") < 0 && entry_of("z") >= 0);
    long before = steps;
    CHECK(look());
    CHECK_EQ(steps, before);
    find_file("u.app")->unreadable = false;
    CHECK(look());
    CHECK(entry_of("u") >= 0);
    before = steps;
    CHECK(look());
    CHECK_EQ(steps, before);

    /* A file that is not a package is read once. */
    put_file("notes.app", (const uint8_t *)"hello", 5);
    CHECK(look());
    long times = find_file("notes.app")->opened;
    before = steps;
    CHECK(look());
    CHECK_EQ(find_file("notes.app")->opened, times);
    CHECK_EQ(steps, before);
}

/* A shelf of more than one sector and a file that cannot be read: later looks erase nothing. */
static void big_shelf(void)
{
    char name[16], id[16];
    fresh(13);
    for (int i = 0; i < 60; i++) {
        snprintf(name, sizeof name, "big-%02d.app", i);
        snprintf(id, sizeof id, "big-%02d", i);
        put_package(name, id, "1.0.0", 1000, 1);
    }
    put_package("u.app", "u", "1.0.0", 1000, 2);
    find_file("u.app")->unreadable = true;
    CHECK(look());
    CHECK(lib.shelf > 4096);
    CHECK_EQ(library_count(&lib), 60);
    long before = erases;
    for (int i = 0; i < 3; i++)
        CHECK(look());
    CHECK_EQ(erases, before);
    CHECK_EQ(library_count(&lib), 60);
}

/* The card is read in library_look alone, so that it can run on a task of its own, and
 * library_look_end needs only flash: with 45 apps on the card it reads nothing from the card and
 * erases only the sectors of the new shelf, and none when nothing changed. A look that started
 * before the list changed is not used. */
static void apart(void)
{
    char name[16], id[16];
    fresh(13);
    for (int i = 0; i < 45; i++) {
        snprintf(name, sizeof name, "app-%02d.app", i);
        snprintf(id, sizeof id, "app-%02d", i);
        put_package(name, id, "1.0.0", 1000, 1);
    }
    int rounds = 0;
    long most = 0;
    do {
        library_look_start(&lib, work);
        CHECK(library_look(&lib, work));
        long calls = folder_calls + opens, before = erases;
        CHECK_EQ(library_look_end(&lib, work), LIBRARY_MADE);
        CHECK_EQ(folder_calls + opens, calls);
        CHECK(erases - before <= (long)(lib.shelf + 4095) / 4096);
        most = erases - before > most ? erases - before : most;
    } while (lib.more && ++rounds < 10);
    CHECK_EQ(rounds, 2);
    CHECK_EQ(library_count(&lib), 45);
    printf("info: 45 apps make a shelf of %u bytes, a look that adds some erases %ld sectors\n",
           (unsigned)lib.shelf, most);

    long opened_before = opens, before = steps;
    library_look_start(&lib, work);
    CHECK(library_look(&lib, work));
    CHECK_EQ(opens, opened_before);
    CHECK_EQ(library_look_end(&lib, work), LIBRARY_KEPT);
    CHECK_EQ(steps, before);

    put_package("new.app", "new", "1.0.0", 1000, 2);
    library_look_start(&lib, work);
    CHECK(library_look(&lib, work));
    const char *why;
    CHECK(catalog_install(&lib.catalog, package("other", "1.0.0", 3000, 3), 3000, &why) >= 0);
    library_start(&lib);
    before = steps;
    CHECK_EQ(library_look_end(&lib, work), LIBRARY_AGAIN);
    CHECK_EQ(steps, before);
    CHECK(entry_of("new") < 0);
    CHECK(look());
    CHECK(entry_of("new") >= 0 && entry_of("other") >= 0);
    CHECK_EQ(library_count(&lib), 47);
    all_intact();
}

/* Icons of almost 3 KB: a look keeps the entries of new files in LIBRARY_ADDED bytes, and leaves
 * those that do not fit for the next look. */
static void wide_icons(void)
{
    static uint8_t p[4000];
    char name[16];
    fresh(13);
    for (int i = 0; i < 6; i++) {
        make(p, "x", "1.0.0", sizeof p, 1);
        os_package_t *h = (os_package_t *)(void *)p;
        uint32_t at = 136;
        h->icon = at;
        p[at] = GFX_PATH_MOVE << 6 | 1;
        for (at += 3; at < 136 + 2700; at += 127)
            p[at] = GFX_PATH_LINE << 6 | 63;
        p[at] = GFX_PATH_END;
        h->app = OS_APP_DATA + ((at + 4) & ~3u);
        h->code = ((at + 4) & ~3u) + 24;
        snprintf(h->id, sizeof h->id, "wide-%d", i);
        seal(p);
        CHECK(catalog_icon_size(h) > 2700);
        snprintf(name, sizeof name, "wide-%d.app", i);
        put_file(name, p, sizeof p);
    }
    CHECK(library_refresh(&lib, work));
    CHECK(lib.more);
    CHECK(library_count(&lib) >= 2 && library_count(&lib) < 6);
    CHECK(look());
    CHECK_EQ(library_count(&lib), 6);
    for (int i = 0; i < 6; i++) {
        snprintf(name, sizeof name, "wide-%d", i);
        CHECK(library_app(&lib, entry_of(name), "en").icon);
    }
    long before = steps;
    CHECK(look());
    CHECK_EQ(steps, before);
}

/* A look reads LIBRARY_NEW_MAX new files at most, and the next one goes on. */
static void in_parts(void)
{
    char name[16], id[16];
    fresh(13);
    for (int i = 0; i < 2 * LIBRARY_NEW_MAX + 5; i++) {
        snprintf(name, sizeof name, "p-%02d.app", i);
        snprintf(id, sizeof id, "p-%02d", i);
        put_package(name, id, "1.0.0", 1000, 1);
    }
    long before = opens;
    CHECK(library_refresh(&lib, work));
    CHECK_EQ(opens - before, LIBRARY_NEW_MAX);
    CHECK(lib.more);
    CHECK_EQ(library_count(&lib), LIBRARY_NEW_MAX);
    CHECK(library_refresh(&lib, work));
    CHECK_EQ(library_count(&lib), 2 * LIBRARY_NEW_MAX);
    CHECK(library_refresh(&lib, work));
    CHECK(!lib.more);
    CHECK_EQ(library_count(&lib), 2 * LIBRARY_NEW_MAX + 5);
    list_sane();

    /* Opening reads them all first. */
    empty_card();
    for (int i = 0; i < 2 * LIBRARY_NEW_MAX + 5; i++) {
        snprintf(name, sizeof name, "q-%02d.app", i);
        snprintf(id, sizeof id, "q-%02d", i);
        put_package(name, id, "1.0.0", 1000, 1);
    }
    CHECK(library_refresh(&lib, work));
    CHECK(lib.more);
    CHECK_EQ(open_app("q-00"), LIBRARY_READY);
    CHECK(!lib.more);
    CHECK_EQ(library_count(&lib), 2 * LIBRARY_NEW_MAX + 5);
}

/* The only two pages in a row that a newer 2-page version could take are the old version's and a
 * copy's. The old version keeps its page until the copy is whole, so it opens. */
static void own_room(void)
{
    fresh(5);
    install(package("only-a", "1.0.0", 3000, 1));
    put_package("alpha.app", "alpha", "1.0.0", 3000, 2);
    put_package("beta.app", "beta", "1.0.0", 3000, 3);
    CHECK(look());
    CHECK_EQ(open_app("alpha"), LIBRARY_READY);
    CHECK_EQ(open_app("beta"), LIBRARY_READY);
    install(package("only-b", "1.0.0", 3000, 4));
    CHECK_EQ(lib.catalog.first[catalog_find(&lib.catalog, "alpha")], 1);
    CHECK_EQ(lib.catalog.first[catalog_find(&lib.catalog, "beta")], 2);

    put_package("alpha.app", "alpha", "2.0.0", OS_APP_PAGE + 3000, 5);
    CHECK(look());
    CHECK_EQ(open_app("alpha"), LIBRARY_READY);
    CHECK(!strcmp(in_flash("alpha")->version, "1.0.0") && in_flash("beta"));

    /* With a free page next to the copy, the new version goes there. */
    catalog_forget(&lib.catalog, catalog_find(&lib.catalog, "only-b"));
    start();
    CHECK(look());
    CHECK_EQ(open_app("alpha"), LIBRARY_READY);
    CHECK(!strcmp(in_flash("alpha")->version, "2.0.0") && !in_flash("beta"));
    CHECK_EQ(lib.catalog.first[catalog_find(&lib.catalog, "alpha")], 2);
    all_intact();
}

/* When the uses reach 255 they are numbered again from 1, in the same order. */
static void squeezing(void)
{
    fresh(5);
    put_package("a.app", "a", "1.0.0", 3000, 1);
    put_package("b.app", "b", "1.0.0", 3000, 2);
    put_package("c.app", "c", "1.0.0", OS_APP_PAGE + 3000, 3);
    CHECK(look());
    CHECK_EQ(open_app("a"), LIBRARY_READY);
    CHECK_EQ(open_app("b"), LIBRARY_READY);
    CHECK_EQ(open_app("c"), LIBRARY_READY);
    lib.used[0] = 250;
    lib.used[1] = 255;
    lib.used[2] = lib.used[3] = 200;
    lib.used_changed = false;
    CHECK_EQ(open_app("a"), LIBRARY_READY);
    CHECK(lib.used_changed);
    CHECK_EQ(lib.used[0], 4);
    CHECK_EQ(lib.used[1], 3);
    CHECK_EQ(lib.used[2], 1);
    CHECK_EQ(lib.used[3], 1);

    /* The order holds: c was used longest ago. */
    put_package("d.app", "d", "1.0.0", 3000, 4);
    CHECK(look());
    CHECK_EQ(open_app("d"), LIBRARY_READY);
    CHECK(!in_flash("c") && in_flash("a") && in_flash("b"));
}

/* The shelf as library.c lays it out: a header of four words, then entries that start with their
 * length, with the id at 24 and the file's name at 92. */
enum { SHELF_HEAD = 16, ENTRY_ID = 24, ENTRY_FILE = 92 };

static uint8_t *shelf_page(void)
{
    return flash + (pages - 1) * OS_APP_PAGE;
}

static uint32_t shelf_word(int i)
{
    uint32_t w;
    memcpy(&w, shelf_page() + 4 * i, 4);
    return w;
}

static void set_shelf_word(int i, uint32_t w)
{
    memcpy(shelf_page() + 4 * i, &w, 4);
}

/* Makes the checksum fit again, so that only what it does not cover is wrong. */
static void reseal_shelf(void)
{
    uint32_t bytes = shelf_word(2);
    if (bytes >= SHELF_HEAD && bytes <= OS_APP_PAGE)
        set_shelf_word(1, catalog_crc(0, shelf_page() + SHELF_HEAD, bytes - SHELF_HEAD));
}

/* A long file name and a 250-byte icon. With translations the entry needs 424 bytes:
 * after 154 of them the page has room for the name but not the icon. */
static void crowded_file(int i, bool translated)
{
    char name[NAME], id[16];
    unsigned number = (unsigned)i % 1000;
    CHECK_EQ(number, i);
    CHECK_EQ(snprintf(name, sizeof name, "wide-%03u-%050u.app", number, number),
             LIBRARY_NAME_MAX);
    CHECK_EQ(snprintf(id, sizeof id, "wide-%03u", number), 8);
    uint8_t p[1024];
    make(p, id, "1.0.0", sizeof p, 1);
    os_package_t *h = (os_package_t *)(void *)p;
    h->icon = 136;
    p[136] = GFX_PATH_MOVE << 6 | 1;
    p[139] = GFX_PATH_LINE << 6 | 63;
    p[266] = GFX_PATH_LINE << 6 | 59;
    p[385] = GFX_PATH_END;
    if (translated) {
        h->names = 392;
        uint8_t *at = p + h->names;
        for (char code = 'a'; code <= 'z'; code++) {
            memcpy(at, "pa\0Long name", 13);
            at[1] = code;
            at += 13;
        }
        *at = 0;
    }
    h->app = OS_APP_DATA + 740;
    h->code = 764;
    seal(p);
    CHECK_EQ(catalog_icon_size(h), 250);
    put_file(name, p, sizeof p);
}

static void crowded(void)
{
    fresh(45);
    for (int i = 0; i < 200; i++)
        crowded_file(i, false);
    /* A scan must make progress. In particular it cannot reject the same 16 files
     * on every pass because their icons would overflow the shelf. */
    for (int i = 0; i < 13; i++) {
        CHECK(library_refresh(&lib, work));
        CHECK_EQ(lib.more, i < 12);
    }
    CHECK_EQ(library_count(&lib), 200);
    if (lib.more || lib.count != 200)
        return;

    /* Simulate the older shelf: the fingerprint already includes all 200 files. */
    uint32_t fingerprint = shelf_word(3);
    memset(shelf_page(), 0xff, OS_APP_PAGE);
    start();
    file_count = 154;
    CHECK(look());
    CHECK_EQ(lib.shelf, SHELF_HEAD + 154 * 424);
    file_count = 200;
    set_shelf_word(3, fingerprint);
    reseal_shelf();
    start();
    CHECK_EQ(lib.count, 154);
    CHECK(look());
    CHECK_EQ(lib.count, 200);
    start();
    int missing = 0;
    for (int i = 0; i < lib.count; i++) {
        library_app_t a = library_app(&lib, i, "pl");
        CHECK(!strcmp(a.name, "Nazwa"));
        missing += !a.icon;
    }
    CHECK(missing > 0 && missing < 100);
    long before = steps;
    CHECK(look());
    CHECK_EQ(steps, before);
    CHECK_EQ(lib.catalog.count, 0);

    remove_file(files[0].name);
    char path[NAME];
    strcpy(path, files[1].name);
    put_package(path, "replacement", "2.0.0", 2048, 2);
    CHECK(look());
    CHECK_EQ(lib.count, 199);
    CHECK(entry_of("wide-000") < 0 && entry_of("wide-001") < 0);
    CHECK(entry_of("replacement") >= 0);
    CHECK_EQ(open_app("wide-199"), LIBRARY_READY);
    CHECK(library_app(&lib, entry_of("wide-199"), "pl").icon);
    CHECK(on_card(in_flash("wide-199")));

    /* Even translations alone can overflow the page. A missing translation falls
     * back to English until the app has been copied into flash. */
    fresh(45);
    for (int i = 0; i < 205; i++)
        crowded_file(i, true);
    CHECK(look());
    CHECK_EQ(lib.count, 205);
    if (lib.more || lib.count != 205)
        return;
    CHECK(!strcmp(library_app(&lib, 0, "pl").name, "Long name"));
    CHECK(!strcmp(library_app(&lib, 204, "pl").name, "Name"));
    CHECK_EQ(open_app("wide-204"), LIBRARY_READY);
    CHECK(!strcmp(library_app(&lib, 204, "pl").name, "Long name"));
    list_sane();
}

/* A whole batch of unreadable files cannot hold an opening in the scan loop. */
static void stalled(void)
{
    fresh(45);
    put_package("first.app", "first", "1.0.0", 1024, 1);
    CHECK(look());
    for (int i = 0; i <= LIBRARY_NEW_MAX; i++) {
        crowded_file(i, false);
        files[i + 1].unreadable = true;
    }
    CHECK(library_refresh(&lib, work));
    CHECK(!lib.more);
    if (lib.more)
        return;
    CHECK_EQ(open_app("first"), LIBRARY_READY);
    for (int i = 1; i < file_count; i++)
        files[i].unreadable = false;
    CHECK(look());
    CHECK_EQ(lib.count, LIBRARY_NEW_MAX + 2);
}

/* A shelf that was cut off or is damaged counts as empty, and the next refresh makes it again. */
static void damaged_shelf(void)
{
    enum { CASES = 9 };
    for (int k = 0; k < CASES; k++) {
        fresh(13);
        put_package("alpha.app", "alpha", "1.0.0", 3000, 1);
        put_package("beta.app", "beta", "1.0.0", 3000, 2);
        put_package("gamma.app", "gamma", "1.0.0", 3000, 3);
        CHECK(look());
        uint32_t bytes = shelf_word(2);
        uint8_t *first = shelf_page() + SHELF_HEAD;
        uint16_t length;
        memcpy(&length, first, 2);
        switch (k) {
        case 0: /* A bit that changed. */
            shelf_page()[100] ^= 4;
            break;
        case 1: /* The first word was never written. */
            set_shelf_word(0, 0xffffffff);
            break;
        case 2:
            set_shelf_word(2, OS_APP_PAGE + 4);
            break;
        case 3:
            set_shelf_word(2, bytes - 2);
            break;
        case 4: /* Ends inside an entry. */
            set_shelf_word(2, bytes - 8);
            break;
        case 5: /* An entry that runs past the end. */
            length = (uint16_t)(bytes + 4);
            memcpy(first, &length, 2);
            break;
        case 6: /* An id without its end. */
            memset(first + ENTRY_ID, 'a', 16);
            break;
        case 7: /* A file name without its end. */
            memset(first + ENTRY_FILE, 'x', length - ENTRY_FILE);
            break;
        case 8: /* An entry that is too short. */
            length = 8;
            memcpy(first, &length, 2);
            break;
        }
        if (k > 1)
            reseal_shelf();
        start();
        CHECK_EQ(lib.shelf, 0);
        CHECK_EQ(library_count(&lib), 0);
        CHECK(look());
        CHECK_EQ(shelf_word(2), bytes);
        CHECK_EQ(library_count(&lib), 3);
        start();
        CHECK_EQ(library_count(&lib), 3);
    }

    /* One entry more than the shelf may hold. */
    char name[24], id[16];
    fresh(13);
    for (int i = 0; i < LIBRARY_SHELF_MAX; i++) {
        snprintf(name, sizeof name, "s-%03d.app", i);
        snprintf(id, sizeof id, "s-%03d", i);
        put_package(name, id, "1.0.0", 1000, 1);
    }
    CHECK(look());
    CHECK_EQ(library_count(&lib), LIBRARY_SHELF_MAX);
    uint32_t bytes = shelf_word(2), last = SHELF_HEAD;
    for (uint16_t n = 0; last + n < bytes; last += n)
        memcpy(&n, shelf_page() + last, 2);
    uint16_t n;
    memcpy(&n, shelf_page() + last, 2);
    memcpy(shelf_page() + bytes, shelf_page() + last, n);
    shelf_page()[bytes + ENTRY_ID] = 'z';
    set_shelf_word(2, bytes + n);
    reseal_shelf();
    start();
    CHECK_EQ(lib.shelf, 0);
    CHECK(look());
    CHECK_EQ(library_count(&lib), LIBRARY_SHELF_MAX);
}

/* A file whose checksum is wrong with a package at the start of its second page. A copy that
 * stopped halfway would leave that one in flash, found as an app though nothing checked it. */
static void carrier(void)
{
    static uint8_t p[OS_APP_PAGE + 9000];
    make(p, "inner", "9.0.0", 9000, 1);
    memmove(p + OS_APP_PAGE, p, 9000);
    make(p, "carrier", "1.0.0", sizeof p, 2);
    make(p + OS_APP_PAGE, "only", "9.0.0", 9000, 3);
    seal(p); /* Then the body changes. */
    p[OS_APP_PAGE + 5000] ^= 1;
    long total = 0;
    for (long cut = 0;; cut++) {
        fresh(13);
        install(package("only", "1.0.0", 3000, 4));
        put_file("carrier.app", p, sizeof p);
        CHECK(look());
        power(cut);
        library_open_t why = open_app("carrier");
        bool done = !dead;
        long used = steps;
        power(-1);
        start();
        CHECK(!in_flash("carrier"));
        CHECK(!strcmp(in_flash("only")->version, "1.0.0"));
        CHECK_EQ(lib.catalog.count, 1);
        all_intact();
        if (done) {
            CHECK_EQ(why, LIBRARY_GONE);
            total = used;
            break;
        }
    }
    CHECK(total > 10);
}

/* What is copied is exactly what was checked: a file that changed after the shelf was made, with
 * the same header but another body, or longer than its package, is never copied. */
static void swapped(void)
{
    fresh(13);
    put_package("alpha.app", "alpha", "1.0.0", 9000, 1);
    put_package("beta.app", "beta", "1.0.0", 9000, 2);
    CHECK(look());
    CHECK_EQ(open_app("alpha"), LIBRARY_READY);
    put_package("alpha.app", "alpha", "1.1.0", 9000, 3);
    CHECK(look());

    /* Changed behind the shelf's back: the old version opens, and the new one is not in flash. */
    find_file("alpha.app")->data[5000] ^= 1;
    find_file("beta.app")->data[5000] ^= 1;
    CHECK_EQ(open_app("alpha"), LIBRARY_READY);
    CHECK(!strcmp(in_flash("alpha")->version, "1.0.0"));
    CHECK_EQ(open_app("beta"), LIBRARY_GONE);
    CHECK(!in_flash("beta"));

    /* Grown longer than its package says after the shelf was made: the shelf is made again
     * without it. */
    uint8_t *q = malloc(12000);
    memcpy(q, package("gamma", "1.0.0", 9000, 4), 9000);
    memset(q + 9000, 0x55, 3000);
    put_file("gamma.app", q, 9000);
    CHECK(look());
    file_t *f = find_file("gamma.app");
    free(f->data);
    f->data = q;
    f->size = 12000;
    CHECK_EQ(open_app("gamma"), LIBRARY_GONE);
    CHECK(!in_flash("gamma") && entry_of("gamma") < 0);
    all_intact();
}

/* --- After an update from a system without the shelf --- */

/* Makes package `p` one of the first ones, whose header ends before the group and the names. */
static void first_header(uint8_t *p)
{
    ((os_package_t *)(void *)p)->header = CATALOG_HEADER_MIN;
    seal(p);
}

/* Writes a package straight into flash, as a USB flash or an older system put it there. */
static void lay(uint32_t page, const char *id, uint32_t size, uint8_t fill)
{
    memcpy(flash + page * OS_APP_PAGE, package(id, "1.0.0", size, fill), size);
}

/* The partition as tools/apps/build.py makes it: apps one after the other from page 0, the last
 * page erased. Nothing moves, and the shelf is made in the last page. */
static void built(void)
{
    fresh(13);
    lay(0, "calculator", 20000, 1);
    lay(1, "clock", OS_APP_PAGE + 4000, 2);
    lay(3, "files", 30000, 3);
    first_header(flash + 3 * OS_APP_PAGE);
    lay(4, "snake", 2 * OS_APP_PAGE + 100, 4);
    put_package("alpha.app", "alpha", "1.0.0", 3000, 5);
    start();
    CHECK(!lib.waiting);
    CHECK_EQ(lib.catalog.count, 4);
    CHECK_EQ(library_count(&lib), 4);
    CHECK(look());
    CHECK_EQ(library_count(&lib), 5);
    CHECK_EQ(lib.catalog.first[3], 4);
    CHECK(lib.shelf && !memcmp(shelf_page(), "SHL2", 4));
    library_app_t files_app = library_app(&lib, entry_of("files"), "pl");
    CHECK(!strcmp(files_app.name, "Name") && files_app.group == OS_GROUP_NONE && files_app.flash);
    all_intact();
    start();
    CHECK_EQ(library_count(&lib), 5);
}

static uint8_t old_app[3 * OS_APP_PAGE], calculator[20000], clock_app[OS_APP_PAGE + 4000];

/* Lays out two apps from page 0 and an old one of `size` bytes at `page`, the last ones, and moves
 * it with the power going after `cut` steps, or not at all for -1. Then starts again and checks
 * that the old app is in flash once and whole. Returns the steps of the refresh. */
static long move_once(uint32_t page, uint32_t size, long cut)
{
    fresh(13);
    memcpy(flash, calculator, sizeof calculator);
    memcpy(flash + OS_APP_PAGE, clock_app, sizeof clock_app);
    memcpy(flash + page * OS_APP_PAGE, old_app, size);
    lib.used[page] = 7;
    put_package("alpha.app", "alpha", "1.0.0", 3000, 5);
    start();
    CHECK(lib.waiting);
    CHECK_EQ(library_count(&lib), 3);
    CHECK_EQ(open_app("old"), LIBRARY_READY);
    uint8_t use = lib.used[page];
    power(cut);
    bool card_seen = library_refresh(&lib, work);
    bool done = !dead;
    long used = steps;
    power(-1);
    start();
    /* Compared with the package, which is quicker than its checksum. */
    CHECK_EQ(lib.catalog.count, 3);
    const os_package_t *now = in_flash("old");
    CHECK(now && now->size == size && !memcmp(now, old_app, size));
    if (done) {
        int i = catalog_find(&lib.catalog, "old");
        CHECK(card_seen && !lib.waiting && lib.catalog.first[i] < 12);
        CHECK_EQ(lib.used[lib.catalog.first[i]], use);
    }
    /* Whatever the cut left, the next refresh finishes. */
    CHECK(look());
    now = in_flash("old");
    CHECK(!lib.waiting && now && !memcmp(now, old_app, size));
    CHECK(lib.catalog.first[catalog_find(&lib.catalog, "old")] < 12);
    CHECK_EQ(library_count(&lib), 4);
    if (done) {
        library_app_t a = library_app(&lib, entry_of("old"), "pl");
        CHECK(!strcmp(a.name, "Name") && a.group == OS_GROUP_NONE && a.flash);
        CHECK_EQ(open_app("alpha"), LIBRARY_READY);
        all_intact();
    }
    return used;
}

/* An app from before the shelf in its page: it moves to free pages, the shelf follows, and a cut at
 * any step leaves the app in one place or the other. In the middle of a long copy, where one sector
 * after another is written, every fifth step is enough. */
static void moving(void)
{
    static const struct {
        uint32_t page, size;
    } apps[] = {{12, 3000}, {11, OS_APP_PAGE + 3000}, {10, 2 * OS_APP_PAGE + 3000}};
    make(calculator, "calculator", "1.0.0", sizeof calculator, 1);
    make(clock_app, "clock", "1.0.0", sizeof clock_app, 2);
    for (size_t k = 0; k < sizeof apps / sizeof *apps; k++) {
        make(old_app, "old", "1.0.0", apps[k].size, 3);
        first_header(old_app); /* As 0.1.0-alpha.1 built them. */
        long total = move_once(apps[k].page, apps[k].size, -1);
        CHECK(total > 10);
        for (long cut = 0; cut < total; cut += cut < 40 || cut > total - 40 ? 1 : 5)
            move_once(apps[k].page, apps[k].size, cut);
    }

    /* No free pages: the shelf waits, and nothing is written. */
    fresh(13);
    for (uint32_t page = 0; page < 13; page++) {
        char id[8];
        snprintf(id, sizeof id, "app%u", (unsigned)page);
        lay(page, id, 3000, (uint8_t)page);
    }
    put_package("alpha.app", "alpha", "1.0.0", 3000, 5);
    start();
    CHECK(lib.waiting);
    long before = steps;
    CHECK(look());
    CHECK_EQ(steps, before);
    CHECK_EQ(library_count(&lib), 13);
    CHECK_EQ(open_app("app12"), LIBRARY_READY);
    card = false;
    CHECK(!library_refresh(&lib, work));
    card = true;

    /* The app in the way taken away through the catalog: the shelf no longer waits. */
    catalog_forget(&lib.catalog, catalog_find(&lib.catalog, "app12"));
    CHECK(look());
    CHECK(!lib.waiting && lib.shelf);
    CHECK_EQ(library_count(&lib), 13);
    CHECK(entry_of("alpha") >= 0 && entry_of("app12") < 0);
    lay(12, "app12", 3000, 12);
    start();
    CHECK(lib.waiting);

    /* Once an app is taken away, there is room. */
    catalog_forget(&lib.catalog, catalog_find(&lib.catalog, "app3"));
    start();
    CHECK(look());
    CHECK(!lib.waiting);
    CHECK_EQ(lib.catalog.first[catalog_find(&lib.catalog, "app12")], 3);
    CHECK_EQ(library_count(&lib), 13);
    all_intact();
}

/* Only an app in the last page, as an older system leaves it on a device it used little: the shelf
 * waits, then the app moves to the first page and the shelf takes its place. */
static void last_alone(void)
{
    fresh(13);
    lay(12, "plum", 3000, 1);
    start();
    CHECK(lib.waiting);
    CHECK_EQ(lib.catalog.count, 1);
    CHECK_EQ(library_count(&lib), 1);
    CHECK_EQ(open_app("plum"), LIBRARY_READY);
    CHECK(look());
    CHECK(!lib.waiting && lib.shelf);
    CHECK_EQ(lib.catalog.first[catalog_find(&lib.catalog, "plum")], 0);
    CHECK_EQ(library_count(&lib), 1);
    CHECK_EQ(open_app("plum"), LIBRARY_READY);
    start();
    CHECK(!lib.waiting && lib.shelf);
    CHECK_EQ(lib.catalog.count, 1);
}

/* --- Random steps against a model --- */

static uint32_t seed = 1;

static uint32_t random_below(uint32_t n)
{
    seed = seed * 1103515245 + 12345;
    return (seed >> 8) % n;
}

static const char *const versions_of[] = {"1.0.0", "1.1.0", "1.2.0-beta.1", "2.0.0"};

/* The newest package of `id` on the card whose header is good, with its version. NULL for none. */
static const file_t *newest(const char *id)
{
    const file_t *best = NULL;
    for (int i = 0; i < file_count; i++) {
        const file_t *f = &files[i];
        const os_package_t *p = (const os_package_t *)(const void *)f->data;
        if (f->size < sizeof *p || p->magic != OS_PACKAGE_MAGIC || p->size != f->size ||
            strcmp(p->id, id))
            continue;
        if (!best || catalog_compare(p->version,
                                     ((const os_package_t *)(const void *)best->data)->version) > 0)
            best = f;
    }
    return best;
}

/* Whether every run of `count` pages holds an app that has to stay: one that is nowhere else, or
 * the version of `id` that a new one replaces. That one goes only once the copy is whole, so that
 * it can still open if the copy fails. */
static bool blocked(uint32_t count, const char *id)
{
    const catalog_t *c = &lib.catalog;
    for (uint32_t page = 0; page + count <= c->pages; page++) {
        bool stays = false;
        for (int i = 0; i < c->count; i++) {
            const os_package_t *p = catalog_app(c, i);
            stays |= c->first[i] < page + count && c->first[i] + catalog_pages(p) > page &&
                     (!on_card(p) || !strcmp(p->id, id));
        }
        if (!stays)
            return false;
    }
    return true;
}

static void add_random_file(void)
{
    char name[16], id[8];
    snprintf(name, sizeof name, "f%u.app", (unsigned)random_below(40));
    snprintf(id, sizeof id, "app%u", (unsigned)random_below(14));
    const char *version = versions_of[random_below(4)];
    /* One version of an id on the card at a time, so that the newest is clear. */
    for (int i = 0; i < file_count; i++) {
        const os_package_t *p = (const os_package_t *)(const void *)files[i].data;
        if (files[i].size >= sizeof *p && !strcmp(p->id, id) && !strcmp(p->version, version) &&
            strcmp(files[i].name, name))
            return;
    }
    uint32_t pages_of = random_below(10) ? 1 : 2 + random_below(3);
    uint32_t size = (pages_of - 1) * OS_APP_PAGE + 300 + random_below(20000);
    uint8_t *p = (uint8_t *)package(id, version, size, (uint8_t)random_below(256));
    switch (random_below(12)) {
    case 0:
        p[200] ^= 1; /* Damaged inside: found when it is copied. */
        break;
    case 1:
        p[0] = 0; /* Not an app. */
        break;
    case 2:
        ((os_package_t *)(void *)p)->api = 3;
        seal(p);
        break;
    }
    put_file(name, p, size);
}

typedef struct {
    char id[16];
    uint8_t *data;
    uint32_t size;
} kept_t;

/* The apps in flash before a step. */
static kept_t before[CATALOG_APPS_MAX];
static int before_count;

static void remember(void)
{
    for (int i = 0; i < before_count; i++)
        free(before[i].data);
    before_count = lib.catalog.count;
    for (int i = 0; i < before_count; i++) {
        const os_package_t *p = catalog_app(&lib.catalog, i);
        memcpy(before[i].id, p->id, sizeof before[i].id);
        before[i].size = p->size;
        before[i].data = malloc(p->size);
        memcpy(before[i].data, p, p->size);
    }
}

/* Every app in flash is whole. Those that were there before the step as they are now were checked
 * then, which leaves the checksums of the few that changed. */
static void new_intact(void)
{
    for (int i = 0; i < lib.catalog.count; i++) {
        const os_package_t *p = catalog_app(&lib.catalog, i);
        bool same = false;
        for (int k = 0; k < before_count && !same; k++)
            same = before[k].size == p->size && !memcmp(before[k].data, p, p->size);
        if (!same)
            CHECK(intact(&lib.catalog, i));
    }
}

/* Of the apps in flash before the step that are not on the card, none is gone, and only `opened`
 * may have a new version. */
static bool kept(const char *opened_id)
{
    bool ok = true;
    for (int i = 0; i < before_count; i++) {
        const os_package_t *was = (const os_package_t *)(const void *)before[i].data;
        const os_package_t *now = in_flash(before[i].id);
        if (on_card(was))
            continue;
        ok &= now != NULL;
        if (now && strcmp(before[i].id, opened_id))
            ok &= now->size == was->size && !memcmp(now, was, was->size);
    }
    return ok;
}

/* The list after a refresh: every app in flash and every good package on the card. */
static bool listed_right(void)
{
    bool ok = true;
    int expected = lib.catalog.count;
    for (int i = 0; i < file_count; i++) {
        const file_t *f = &files[i];
        const os_package_t *p = (const os_package_t *)(const void *)f->data;
        bool good = !catalog_check(p, f->size, f->size) && p->size == f->size;
        if (good && newest(p->id) == f && !in_flash(p->id))
            expected++;
        if (good && entry_of(p->id) < 0)
            ok = false;
    }
    return ok && library_count(&lib) == expected;
}

/* What opening `id` should have done, given the card. When the shelf says that flash has the
 * version to open, the card is not looked at. */
static bool opened_right(const char *id, library_open_t why, const kept_t *was, bool shelf_flash)
{
    const file_t *f = newest(id);
    const os_package_t *c = f ? (const os_package_t *)(const void *)f->data : NULL;
    const os_package_t *old = was ? (const os_package_t *)(const void *)was->data : NULL;
    const os_package_t *now = in_flash(id);
    bool good = c && !catalog_check(c, f->size, f->size) &&
                catalog_crc(0, (const uint8_t *)c + 16, c->size - 16) == c->crc;
    bool runs = c && c->api >= 1 && c->api <= 2 && c->needs <= 50;
    int newer = c && old ? catalog_compare(c->version, old->version) : 1;
    bool wins = c && (!old || newer > 0 || (!newer && c->crc != old->crc));
    if (!c && !old)
        return why == LIBRARY_GONE;
    if (!wins || shelf_flash)
        return why == LIBRARY_READY && now && !memcmp(now, old, old->size);
    if (why == LIBRARY_READY && now && now->size == c->size && !memcmp(now, c, c->size))
        return true;
    if (old) /* The card's version could not be had. */
        return why == LIBRARY_READY && now && !memcmp(now, old, old->size) &&
               (!good || !runs || blocked(catalog_pages(c), id));
    if (!runs)
        return why == LIBRARY_TOO_NEW;
    if (why == LIBRARY_FULL)
        return blocked(catalog_pages(c), id);
    return !good && why == LIBRARY_GONE;
}

/* Steps from seed `from` on. Returns false at the first one that went wrong. */
static bool random_steps(uint32_t from, int count, int counts[8])
{
    char id[8];
    bool ok = true;
    seed = from;
    fresh(13);
    for (int i = 0; i < 3; i++) {
        snprintf(id, sizeof id, "app%d", 11 + i);
        install(package(id, "1.0.0", 3000 + OS_APP_PAGE * (uint32_t)i, 7));
    }
    for (int step = 0; step < count && ok; step++) {
        int failures = test_failures;
        remember();
        bool card_was = card, refreshed = false;
        static char opened_id[16];
        opened_id[0] = 0;
        unsigned kind = random_below(16);
        counts[kind / 2]++;
        if (kind < 5) {
            add_random_file();
        } else if (kind < 6 && file_count) {
            remove_file(files[random_below((uint32_t)file_count)].name);
        } else if (kind < 7) {
            card = !card;
        } else if (kind < 9) {
            /* As the screens do: again while new files wait. */
            for (int n = 0; (refreshed = library_refresh(&lib, work)) && lib.more; n++)
                CHECK(n < 20);
            CHECK(refreshed == card);
        } else if (kind < 13 && library_count(&lib)) {
            int i = (int)random_below((uint32_t)library_count(&lib)), index;
            snprintf(opened_id, sizeof opened_id, "%s", library_app(&lib, i, "en").id);
            const kept_t *was = NULL;
            for (int k = 0; k < before_count; k++)
                if (!strcmp(before[k].id, opened_id))
                    was = &before[k];
            bool shelf_flash = library_app(&lib, i, "en").flash;
            library_open_t why = library_open(&lib, i, work, &index);
            bool right = card  ? opened_right(opened_id, why, was, shelf_flash)
                         : was ? why == LIBRARY_READY
                               : why != LIBRARY_READY && why != LIBRARY_GONE;
            CHECK(right);
            if (!right)
                printf("  seed %u, step %d: opening %s gave %d\n", (unsigned)from, step, opened_id,
                       why);
        } else if (kind < 14) {
            start();
        } else {
            /* The power goes during a refresh or an opening, or the card during one. */
            bool cut = random_below(2);
            if (cut)
                power((long)random_below(400));
            else
                reads_left = (long)random_below(8);
            if (random_below(2) || !library_count(&lib)) {
                library_refresh(&lib, work);
            } else {
                int index, i = (int)random_below((uint32_t)library_count(&lib));
                snprintf(opened_id, sizeof opened_id, "%s", library_app(&lib, i, "en").id);
                library_open(&lib, i, work, &index);
            }
            power(-1);
            reads_left = -1;
            card = card_was;
            if (cut)
                start();
        }
        new_intact();
        list_sane();
        ok = test_failures == failures && kept(opened_id) && (!refreshed || listed_right());
        CHECK(ok);
        if (!ok)
            printf("  seed %u, step %d failed, kind %u\n", (unsigned)from, step, kind);
    }
    for (int i = 0; i < before_count; i++)
        free(before[i].data);
    before_count = 0;
    return ok;
}

/* With no arguments, the random steps of a few seeds. `test_library 1 50` runs seeds 1 to 50, and
 * a third number gives the steps of each. */
/* A package with a cover at `at`, after its names and icon, each byte of it its place. */
static const uint8_t *cover_at(uint32_t at, const char *id, uint32_t size, uint8_t fill)
{
    make(package_room, id, "1.0.0", size, fill);
    os_package_t *p = (os_package_t *)(void *)package_room;
    p->code = 160 + OS_COVER_BYTES;
    p->cover = at;
    for (uint32_t i = 0; i < OS_COVER_BYTES; i++)
        package_room[at + i] = (uint8_t)(i * 7 + fill);
    return package_room;
}

static const uint8_t *with_cover(const char *id, uint32_t size, uint8_t fill)
{
    cover_at(160, id, size, fill);
    seal(package_room);
    return package_room;
}

/* As the builder makes it without a network section, a name in another language and an icon: the
 * header ends with the offset of the cover, and the cover is next. */
static const uint8_t *bare_cover(const char *id, uint32_t size, uint8_t fill)
{
    cover_at(HEADER_BYTES, id, size, fill);
    os_package_t *p = (os_package_t *)(void *)package_room;
    p->icon = p->names = 0;
    p->app = OS_APP_DATA + p->code - 24;
    seal(package_room);
    return package_room;
}

static bool cover_of(const uint8_t *cover, uint8_t fill)
{
    for (uint32_t i = 0; cover && i < OS_COVER_BYTES; i++)
        if (cover[i] != (uint8_t)(i * 7 + fill))
            return false;
    return cover;
}

/* Covers lie beyond what the shelf reads of a file, and are read from the card only when asked,
 * and only from the file the shelf knows. */
static void covers(void)
{
    static uint8_t room[OS_COVER_BYTES];
    fresh(13);
    install(with_cover("flashed", 30000, 1));
    put_file("card.app", with_cover("card", 30000, 2), 30000);
    put_package("plain.app", "plain", "1.0.0", 3000, 3);
    CHECK(library_refresh(&lib, work));
    CHECK_EQ(library_count(&lib), 3);
    library_cover_file_t request, plain;
    const uint8_t *flashed = library_cover(&lib, entry_of("flashed"));
    CHECK(flashed && flashed == (const uint8_t *)in_flash("flashed") + 160 && cover_of(flashed, 1));
    long opened_before = opens;
    CHECK(!library_cover_file(&lib, entry_of("flashed"), &request));
    CHECK(!library_card_file(&lib, entry_of("flashed"), &request));
    CHECK(!library_cover(&lib, entry_of("card")));
    CHECK(library_cover_file(&lib, entry_of("card"), &request));
    CHECK_EQ(opens, opened_before);
    CHECK(library_read_cover(&lib, &request, room) && cover_of(room, 2));
    CHECK(!opened);
    CHECK(library_cover_file(&lib, entry_of("plain"), &plain));
    CHECK(!library_read_cover(&lib, &plain, room));
    CHECK(!opened);

    /* Another file of the same name, not read yet; no card. */
    memset(room, 0, sizeof room);
    put_file("card.app", with_cover("card", 30004, 4), 30004);
    CHECK(!library_read_cover(&lib, &request, room));
    CHECK(library_refresh(&lib, work));
    /* A delayed read still asks for the original file, even after the shelf changed. */
    CHECK(!library_read_cover(&lib, &request, room));
    CHECK(library_cover_file(&lib, entry_of("card"), &request));
    CHECK(library_read_cover(&lib, &request, room) && cover_of(room, 4));
    put_file("card.app", bare_cover("card", 30004, 5), 30004);
    CHECK(library_refresh(&lib, work));
    CHECK(library_cover_file(&lib, entry_of("card"), &request));
    CHECK(library_read_cover(&lib, &request, room) && cover_of(room, 5));
    put_file("card.app", with_cover("card", 30004, 4), 30004);
    CHECK(library_refresh(&lib, work));
    CHECK(library_cover_file(&lib, entry_of("card"), &request));
    card = false;
    CHECK(!library_read_cover(&lib, &request, room));
    card = true;

    /* Once opened it is in flash, and drawn from there. */
    CHECK_EQ(open_app("card"), LIBRARY_READY);
    CHECK(!library_cover_file(&lib, entry_of("card"), &request));
    CHECK(library_cover(&lib, entry_of("card")) == (const uint8_t *)in_flash("card") + 160);
    CHECK(library_card_file(&lib, entry_of("card"), &request) && !strcmp(request.name, "card.app"));
    CHECK(request.size == 30004 && request.crc == in_flash("card")->crc);
}

static void put_opener(const char *name, const char *id, const char *version, const char *endings,
                       uint32_t bytes)
{
    static uint8_t p[3000];
    make_opener(p, id, version, sizeof p, 1, endings, bytes);
    put_file(name, p, sizeof p);
}

/* What the shelf in flash says `id` opens, read without the library, and how many entries it has. */
static const char *shelved(const char *id, int *count)
{
    uint32_t at = 0, bytes = library_shelf(shelf_page());
    const char *found = NULL;
    library_shelved_t e;
    for (*count = 0; library_shelved(shelf_page(), bytes, &at, &e); ++*count)
        if (!strcmp(e.id, id))
            found = e.opens;
    return found;
}

/* The endings of the apps that are only on the card are on the shelf. */
static void opens_on_the_shelf(void)
{
    static const char books[] = "epub\0txt\0", most[] = "aaaa\0bbbb\0cccc\0dddd\0eeee\0ffff\0gggg\0hhhh\0";
    int n;
    fresh(13);
    CHECK_EQ(library_shelf(shelf_page()), 0);
    put_opener("books.app", "books", "1.0.0", books, sizeof books);
    put_opener("many.app", "many", "2.0.0", most, sizeof most);
    put_opener("wrong.app", "wrong", "1.0.0", "EPUB\0", 6);
    put_package("plain.app", "plain", "1.0.0", 3000, 2);
    put_file("notes.app", (const uint8_t *)"not an app", 10);
    CHECK(look());
    CHECK_EQ(library_count(&lib), 4);
    const char *found = shelved("books", &n);
    CHECK_EQ(n, 4); /* Without the file that is no app. */
    CHECK(found && !memcmp(found, books, sizeof books));
    found = shelved("many", &n);
    CHECK(found && !memcmp(found, most, sizeof most));
    CHECK(!shelved("wrong", &n) && !shelved("plain", &n));
    CHECK(!strcmp(library_app(&lib, entry_of("books"), "pl").name, "Nazwa"));
    CHECK(library_app(&lib, entry_of("books"), "pl").icon);
    start();
    CHECK_EQ(library_count(&lib), 4);
    CHECK(!strcmp(library_app(&lib, entry_of("many"), "pl").name, "Nazwa"));

    /* A new version changes them, and one kept from the last shelf stays. */
    put_opener("books.app", "books", "1.1.0", "fb2\0", 5);
    CHECK(look());
    found = shelved("books", &n);
    CHECK(found && !strcmp(found, "fb2"));
    CHECK(shelved("many", &n));

    /* The shelf of the system before: the same bytes under the old mark are no shelf, and it is
     * made again. */
    set_shelf_word(0, 0x464C4853);
    CHECK_EQ(library_shelf(shelf_page()), 0);
    start();
    CHECK_EQ(library_count(&lib), 0);
    CHECK(look());
    CHECK_EQ(library_count(&lib), 4);
    CHECK(library_shelf(shelf_page()) && shelved("many", &n));

    /* Endings that go on into the names, or lie outside the entry. */
    for (int i = 0; i < 5; i++) {
        uint32_t whole = shelf_word(2);
        uint8_t *first = shelf_page() + SHELF_HEAD;
        while (strcmp((char *)first + ENTRY_ID, "books")) {
            uint16_t length;
            memcpy(&length, first, 2);
            first += length;
        }
        uint16_t at;
        memcpy(&at, first + ENTRY_FILE - 4, 2);
        CHECK(!strcmp((char *)first + at, "fb2"));
        /* The fourth one is "Nazwa" of the names, the last one an ending in capitals. */
        const uint16_t wrong[] = {ENTRY_FILE - 2, ENTRY_FILE, 2000, (uint16_t)(at + 5 + 3), at};
        if (i == 4)
            first[at] = 'F';
        memcpy(first + ENTRY_FILE - 4, &wrong[i], 2);
        reseal_shelf();
        CHECK_EQ(library_shelf(shelf_page()), 0);
        start();
        CHECK(look());
        CHECK_EQ(shelf_word(2), whole);
    }

    /* When the page is full, icons go first, then names, and endings stay. */
    fresh(13);
    for (int i = 0; i < LIBRARY_SHELF_MAX; i++) {
        char name[64], id[16];
        snprintf(name, sizeof name, "%040d.app", i);
        snprintf(id, sizeof id, "f-%03d", i);
        put_opener(name, id, "1.0.0", books, sizeof books);
    }
    CHECK(look());
    int with = 0, named = 0, drawn = 0;
    for (int i = 0; i < library_count(&lib); i++) {
        library_app_t a = library_app(&lib, i, "pl");
        with += shelved(a.id, &n) != NULL;
        named += !strcmp(a.name, "Nazwa");
        drawn += a.icon != NULL;
    }
    CHECK_EQ(n, LIBRARY_SHELF_MAX);
    CHECK(library_shelf(shelf_page()) <= OS_APP_PAGE);
    CHECK_EQ(with, LIBRARY_SHELF_MAX);
    CHECK(named < LIBRARY_SHELF_MAX && drawn <= named);

    /* The longest names and endings: every app is still there, and some keep their endings. */
    fresh(13);
    for (int i = 0; i < LIBRARY_SHELF_MAX; i++) {
        char name[NAME], id[16];
        CHECK_EQ(snprintf(name, sizeof name, "%059d.app", i), LIBRARY_NAME_MAX);
        snprintf(id, sizeof id, "f-%03d", i);
        put_opener(name, id, "1.0.0", most, sizeof most);
    }
    CHECK(look());
    with = 0;
    for (int i = 0; i < library_count(&lib); i++)
        with += shelved(library_app(&lib, i, "en").id, &n) != NULL;
    CHECK_EQ(n, LIBRARY_SHELF_MAX);
    CHECK_EQ(with, (OS_APP_PAGE - SHELF_HEAD - LIBRARY_SHELF_MAX * (ENTRY_FILE + 64)) / 44);
}

/* Two apps on the card and three that are nowhere else, one of them of two pages, in the first
 * pages of a partition of `n`. The one that lies across page 4 is `wide`. */
static void lived_in(uint16_t n)
{
    fresh(n);
    install(package("one", "1.0.0", 3000, 1));
    put_package("two.app", "two", "1.0.0", OS_APP_PAGE + 5, 2);
    CHECK(look());
    CHECK_EQ(open_app("two"), LIBRARY_READY);
    install(package("wide", "1.0.0", OS_APP_PAGE + 100, 3));
    put_package("five.app", "five", "1.0.0", 9000, 4);
    CHECK(look());
    CHECK_EQ(open_app("five"), LIBRARY_READY);
    install(package("six", "1.0.0", 5000, 5));
    CHECK(look());
    CHECK_EQ(lib.catalog.first[catalog_find(&lib.catalog, "wide")], 3);
    CHECK_EQ(lib.catalog.first[catalog_find(&lib.catalog, "six")], 6);
}

static bool alone_there(void)
{
    static const char *const ids[] = {"one", "wide", "six"};
    for (int i = 0; i < 3; i++) {
        int k = catalog_find(&lib.catalog, ids[i]);
        if (k < 0 || !intact(&lib.catalog, k))
            return false;
    }
    return true;
}

/* Pages given up for a guest: what is only in flash moves, or the answer says that it cannot. */
static void yielding(void)
{
    lived_in(13);
    CHECK_EQ(library_yield(&lib, 13, true, work), -1);
    CHECK_EQ(library_yield(&lib, 0, false, work), 0);
    CHECK_EQ(lib.catalog.count, 5);
    CHECK_EQ(library_yield(&lib, 4, false, work), 0);
    CHECK_EQ(lib.catalog.taken, 4);
    CHECK(alone_there());
    CHECK(!in_flash("two") && in_flash("five")); /* No need to take more. */
    list_sane();
    for (int i = 0; i < lib.catalog.count; i++)
        CHECK(lib.catalog.first[i] >= 4);
    /* Nothing goes back there: a copy, an install, a restart that knows. */
    memset(flash, 0, 4 * OS_APP_PAGE);
    CHECK_EQ(open_app("two"), LIBRARY_READY);
    put_package("last.app", "last", "1.0.0", 2 * OS_APP_PAGE, 7);
    CHECK(look());
    CHECK_EQ(open_app("last"), LIBRARY_READY);
    uint32_t most;
    CHECK(catalog_room(&lib.catalog, 1, &most) < 0 || catalog_room(&lib.catalog, 1, &most) >= 4);
    for (uint32_t i = 0; i < 4 * OS_APP_PAGE; i++)
        if (flash[i]) {
            CHECK(false);
            break;
        }
    CHECK(alone_there());
    all_intact();

    /* No room behind: nothing goes, unless the owner says so. */
    lived_in(9);
    CHECK_EQ(library_yield(&lib, 7, false, work), 2); /* `one` moved to the last page. */
    CHECK_EQ(lib.catalog.taken, 0);
    CHECK_EQ(lib.catalog.count, 5);
    CHECK(alone_there());
    all_intact();
    list_sane();
    start();
    CHECK(alone_there());
    CHECK_EQ(library_yield(&lib, 7, true, work), 0);
    CHECK_EQ(lib.catalog.count, 1);
    CHECK(in_flash("one"));
    list_sane();

    /* The apps behind are on the card, so they make room. A file that changed is no copy. */
    lived_in(9);
    find_file("five.app")->data[8999] ^= 1;
    CHECK_EQ(library_yield(&lib, 3, false, work), 0);
    CHECK(in_flash("five") && alone_there());
    lived_in(9);
    card = false;
    CHECK_EQ(library_yield(&lib, 3, false, work), 1); /* `two`, and no card to compare with. */
    CHECK(in_flash("two") && alone_there());

    /* The power goes at every step. */
    lived_in(13);
    power(-1);
    CHECK_EQ(library_yield(&lib, 6, false, work), 0);
    long all = steps;
    CHECK(all > 20);
    for (long cut = 0; cut < all; cut++) {
        lived_in(13);
        power(cut);
        library_yield(&lib, 6, false, work);
        CHECK(dead);
        power(-1);
        start();
        CHECK(alone_there());
        all_intact();
        CHECK(look());
        CHECK_EQ(open_app("two"), LIBRARY_READY);
    }
}

int main(int argc, char **argv)
{
    uint32_t first = argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 10) : 1;
    uint32_t last = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : argc > 1 ? first : 4;
    int steps_of = argc > 3 ? atoi(argv[3]) : 1500, counts[8] = {0};
    basics();
    versions();
    order();
    broken();
    behind();
    many();
    crowded();
    stalled();
    cutting();
    long_names();
    replaced();
    free_first();
    checked_once();
    unreadable();
    in_parts();
    big_shelf();
    apart();
    wide_icons();
    own_room();
    squeezing();
    damaged_shelf();
    carrier();
    swapped();
    built();
    moving();
    last_alone();
    covers();
    opens_on_the_shelf();
    yielding();
    for (uint32_t s = first; s <= last; s++)
        random_steps(s, steps_of, counts);
    printf("info: random steps by kind %d %d %d %d %d %d %d %d\n", counts[0], counts[1], counts[2],
           counts[3], counts[4], counts[5], counts[6], counts[7]);
    empty_card();
    TEST_END();
}
