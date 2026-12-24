/* The native library of apps (card/apps.c) and the launch gate
 * (boot/catalog/gate.c), on the host. The catalog's flash callbacks run on
 * the NOR model, the gate on the stored list of official packages signed
 * by a key made for this build, and opening on a partition in memory with
 * a card of files in memory. */
#include <string.h>
#include "test.h"
#include "tests/nor.h"
#include "card/apps.h"
#include "card/files.h"
#include "boot/catalog/gate.h"
#include "boot/loader/sha256.h"
#include "update/official.h"
#include "gfx/path.h"
#include "vectors.h"

/* --- The stored list of official packages on the NOR model, as in
 * tests/device/official/native.c. --- */

static uint32_t model(uint32_t at)
{
    return at - OFFICIAL_AREA + S3_SECTOR;
}

static bool in_area(uint32_t at, unsigned n)
{
    return at >= OFFICIAL_AREA && n <= OFFICIAL_AREA + 2 * OFFICIAL_COPY - at;
}

static bool model_read(uint32_t at, void *out, unsigned n)
{
    return in_area(at, n) && n <= 256 && s3_flash_read(model(at), out, n);
}

static bool model_program(uint32_t at, const void *bytes, unsigned n)
{
    return in_area(at, n) && s3_flash_program(model(at), bytes, n);
}

static bool model_erase(uint32_t at)
{
    return in_area(at, 4096) && s3_flash_erase(model(at));
}

const official_io_t s3_official_io = {model_read, model_program, model_erase};

/* --- The card: /apps in memory. --- */

enum { FILES = 8 };
typedef struct {
    char name[32];
    const uint8_t *data;
    uint32_t size, changed;
} card_file_t;

static card_file_t files[FILES];
static int file_count, listed_at;
static bool card_in = true, folder_open, file_open;
static os_error_t error;
static const card_file_t *reading;
static uint32_t offset;
static int releases;
/* From this offset on, reads give these bytes: the file is replaced while
 * it is copied. */
static const uint8_t *swapped;
static uint32_t swapped_from;

struct os_folder {
    int unused;
};
struct os_file {
    int unused;
};
static os_folder_t the_folder;
static os_file_t the_file;

os_error_t os_error(void)
{
    return error;
}

os_folder_t *os_folder_open(const char *path)
{
    CHECK(!folder_open && !strcmp(path, "/apps"));
    error = card_in ? OS_OK : OS_NO_CARD;
    if (!card_in)
        return NULL;
    folder_open = true;
    listed_at = 0;
    return &the_folder;
}

bool os_folder_next(os_folder_t *folder, os_entry_t *entry)
{
    CHECK(folder == &the_folder && folder_open);
    error = OS_OK;
    if (listed_at == file_count)
        return false;
    const card_file_t *f = &files[listed_at++];
    *entry = (os_entry_t){.size = f->size, .changed = f->changed};
    memcpy(entry->name, f->name, sizeof f->name);
    return true;
}

void os_folder_close(os_folder_t *folder)
{
    CHECK(folder == &the_folder && folder_open);
    folder_open = false;
}

os_file_t *os_open(const char *path, os_mode_t mode)
{
    CHECK(mode == OS_READ && !file_open && !strncmp(path, "/apps/", 6));
    reading = NULL;
    for (int i = 0; card_in && i < file_count; ++i)
        if (!strcmp(files[i].name, path + 6))
            reading = &files[i];
    if (!reading)
        return NULL;
    file_open = true;
    offset = 0;
    return &the_file;
}

size_t os_read(os_file_t *f, void *data, size_t size)
{
    CHECK(f == &the_file && file_open);
    if (!card_in)
        return 0;
    size_t n = reading->size - offset < size ? reading->size - offset : size;
    memcpy(data, (swapped && offset >= swapped_from ? swapped : reading->data) + offset, n);
    offset += (uint32_t)n;
    return n;
}

bool os_close(os_file_t *f)
{
    CHECK(f == &the_file && file_open);
    file_open = false;
    return true;
}

void s3_files_release(void)
{
    CHECK(!folder_open && !file_open);
    ++releases;
}

static void put(const char *name, const uint8_t *data, uint32_t size)
{
    card_file_t *f = &files[file_count++];
    memset(f, 0, sizeof *f);
    strcpy(f->name, name);
    f->data = data;
    f->size = size;
    f->changed = 1000 + (uint32_t)file_count;
}

/* --- Packages --- */

enum { SMALL = 20000, LARGE = 3 * OS_APP_PAGE + 100 };
static uint8_t alpha[SMALL], beta[SMALL], gamma_[SMALL], large[LARGE];

static void make(uint8_t *out, const char *id, uint32_t size, uint8_t fill)
{
    static const char names[] = "pl\0Nazwa\0";
    static const uint8_t icon[] = {
        GFX_PATH_MOVE << 6 | 1, 10, 10, GFX_PATH_LINE << 6 | 2, 200, 10, 100, 200, GFX_PATH_END};
    os_package_t p = {
        .magic = OS_PACKAGE_MAGIC, .format = OS_PACKAGE_FORMAT, .header = sizeof p, .size = size,
        .api = SUMIOS_API, .needs = 3, .app = OS_APP_DATA + 160, .icon = sizeof p,
        .code = 192, .code_end = size, .names = sizeof p + 9,
    };
    strcpy(p.id, id);
    strcpy(p.name, "Name");
    strcpy(p.version, "1.0.0");
    memset(out, fill, size);
    memcpy(out, &p, sizeof p);
    memcpy(out + sizeof p, icon, sizeof icon);
    memcpy(out + p.names, names, sizeof names);
    ((os_package_t *)(void *)out)->crc = catalog_crc(0, out + 16, size - 16);
}

static void sha(const uint8_t *data, uint32_t size, uint8_t out[32])
{
    s3_sha256_t h;
    s3_sha256_begin(&h);
    s3_sha256_add(&h, data, size);
    s3_sha256_end(&h, out);
}

/* --- The board: a partition in memory --- */

enum { PAGES = 6 };
static _Alignas(16) uint8_t part[PAGES * OS_APP_PAGE];
static long programs, erases;
static bool misprogram;
static long power = -1; /* Changes until it goes, in the middle of the last one. 0 is before any. */

static bool powered(unsigned *n)
{
    if (power > 0)
        --power;
    else if (!power)
        *n = 0;
    if (!power)
        *n /= 2;
    return power != 0;
}

static bool part_read(uint32_t at, void *out, unsigned n)
{
    CHECK(at % 4 == 0 && n % 4 == 0 && n <= S3_PAGE && at + n <= sizeof part);
    memcpy(out, part + at, n);
    return true;
}

static bool part_program(uint32_t at, const void *bytes, unsigned n)
{
    CHECK(at % 4 == 0 && n % 4 == 0 && n && n <= S3_PAGE - at % S3_PAGE && at + n <= sizeof part);
    const uint8_t *b = bytes;
    bool on = powered(&n);
    for (unsigned i = 0; i < n; ++i)
        part[at + i] &= b[i];
    if (misprogram)
        part[at] ^= 0x80;
    ++programs;
    return on;
}

static bool part_erase(uint32_t at)
{
    CHECK(at % S3_SECTOR == 0 && at < sizeof part);
    unsigned n = S3_SECTOR;
    bool on = powered(&n);
    memset(part + at, 0xff, n);
    ++erases;
    return on;
}

/* The list as the stubs know it: what s3_official would say. */
typedef struct {
    const uint8_t *data;
    uint32_t size;
    const char *id;
} listed_t;
static listed_t list[4];
static int list_count;

static bool listed(const uint8_t *digest, uint32_t size, char *id)
{
    for (int i = 0; i < list_count; ++i) {
        uint8_t d[32];
        sha(list[i].data, list[i].size, d);
        if (size == list[i].size && !memcmp(d, digest, 32)) {
            strcpy(id, list[i].id);
            return true;
        }
    }
    return false;
}

static bool named(const char *id, uint32_t size)
{
    for (int i = 0; i < list_count; ++i)
        if (!strcmp(list[i].id, id) && (!size || size == list[i].size))
            return true;
    return false;
}

static bool unreadable; /* The list, half way. */

static bool each(void (*entry)(void *context, const official_entry_t *entry), void *context)
{
    for (int i = 0; i < list_count; ++i) {
        const os_package_t *p = (const void *)list[i].data;
        official_entry_t e = {.kind = OFFICIAL_APP, .size = list[i].size};
        strcpy(e.id, list[i].id);
        memcpy(e.version, p->version, sizeof p->version);
        sha(list[i].data, list[i].size, e.sha256);
        entry(context, &e);
        /* The window of an app that is listed too is no app. */
        e.kind = OFFICIAL_PORTAL;
        strcpy(e.version, "99.0.0");
        entry(context, &e);
    }
    return !unreadable;
}

static const os_app_t mapped_app = {.api = SUMIOS_API};
static image_t mapped_pin;
static uint32_t mapped_at;
static int maps;

static const os_app_t *map(const image_t *pin, uint32_t address)
{
    mapped_pin = *pin;
    mapped_at = address;
    ++maps;
    return &mapped_app;
}

static uint8_t used_kept[LIBRARY_PAGES_MAX];
static int saves;

static bool load(uint8_t *used)
{
    memcpy(used, used_kept, LIBRARY_PAGES_MAX);
    return true;
}

static void save(const uint8_t *used)
{
    memcpy(used_kept, used, LIBRARY_PAGES_MAX);
    ++saves;
}

static _Alignas(16) uint8_t state[S3_APPS_STATE];
static uint32_t lent;
static bool page_busy;

static void *memory(void)
{
    return page_busy ? NULL : state;
}

static uint32_t lent_count(void)
{
    return lent;
}

static const s3_apps_board_t board = {
    .flash = {part, PAGES, part_read, part_program, part_erase},
    .map = map, .listed = listed, .named = named, .each = each,
    .load = load, .save = save, .memory = memory, .lent = lent_count,
};

static _Alignas(16) uint8_t work[S3_APPS_WORK];

static int find(const char *id)
{
    int found = -1;
    for (int k = 0; k < s3_apps_count(); ++k)
        if (!strcmp(s3_apps_app(k, "en").id, id))
            found = k;
    CHECK_EQ(s3_apps_find(id), found);
    return found;
}

static s3_apps_open_t open_app(const char *id, const os_app_t **app)
{
    int k = find(id);
    CHECK(k >= 0);
    const os_package_t *package;
    s3_apps_open_t why = s3_apps_open(k, work, app, &package);
    /* Its header stays readable, and only with an app that opens. */
    CHECK(why == S3_APPS_READY ? package && !strcmp(package->id, id) : !package && !*app);
    return why;
}

/* The pin the board maps holds the SHA-256 of the bytes in flash. */
static bool pin_of(const uint8_t *data, uint32_t size)
{
    uint8_t d[32];
    sha(data, size, d);
    image_t want = {.size = size};
    for (unsigned i = 0; i < 8; ++i)
        want.digest[i] = (uint32_t)d[4 * i] << 24 | (uint32_t)d[4 * i + 1] << 16 |
                         (uint32_t)d[4 * i + 2] << 8 | d[4 * i + 3];
    return !memcmp(&want, &mapped_pin, sizeof want) &&
           !memcmp(part + (mapped_at - S3_APPS), data, size);
}

/* --- The tests --- */

/* The catalog's callbacks on the NOR model, as one page from its start.
 * Only its last 32 KB are used: the first sector is the model's own. */
enum { B = S3_VOLUME / 2 };

static bool nor_read(uint32_t at, void *out, unsigned n)
{
    return s3_flash_read(at, out, n);
}

static bool nor_program(uint32_t at, const void *bytes, unsigned n)
{
    return s3_flash_program(at, bytes, n);
}

static bool nor_erase(uint32_t at)
{
    return s3_flash_erase(at);
}

static void callbacks(void)
{
    static const s3_apps_board_t on_nor = {
        .flash = {disk, 1, nor_read, nor_program, nor_erase}, .memory = memory, .lent = lent_count};
    reset_io();
    memset(disk, 0, sizeof disk);
    s3_apps_start(&on_nor, 0);
    static const uint8_t data[700] = {1, 2, 3, [699] = 9};

    /* Only while an open or a look runs. */
    s3_apps_writable(false);
    CHECK(!s3_apps_erase(B, CATALOG_SECTOR));
    CHECK(!s3_apps_write(B, data, 4));
    CHECK_EQ(nor.programs + nor.erases, 0);

    s3_apps_writable(true);
    CHECK(!s3_apps_erase(B + 100, CATALOG_SECTOR));
    CHECK(!s3_apps_erase(B, 100));
    CHECK(!s3_apps_erase(S3_VOLUME - CATALOG_SECTOR, 2 * CATALOG_SECTOR));
    CHECK(s3_apps_erase(B, 2 * CATALOG_SECTOR));
    for (unsigned i = 0; i < 2 * CATALOG_SECTOR; ++i)
        CHECK(disk[B + i] == 0xff);
    CHECK_EQ(nor.erases, 2);

    /* Odd places and sizes, across flash pages, from any memory. */
    CHECK(s3_apps_write(B + 251, data, sizeof data));
    CHECK(!memcmp(disk + B + 251, data, sizeof data));
    CHECK(disk[B + 250] == 0xff && disk[B + 251 + sizeof data] == 0xff);
    CHECK(s3_apps_write(B + 2, data + 10, 1));
    CHECK(disk[B + 2] == data[10] && disk[B + 3] == 0xff && disk[B + 1] == 0xff);
    CHECK(!s3_apps_write(S3_VOLUME - 2, data, 4));
    CHECK(s3_apps_write(B + 8, NULL, 0));
    CHECK(!nor.invalid);

    /* A write that does not read back fails, and so does an erase. */
    nor.misprogram = true;
    CHECK(!s3_apps_write(B + 1024, data, 8));
    nor.misprogram = false;
    reset_io();
    nor.fail_change = 1;
    nor.partial = 1;
    CHECK(!s3_apps_erase(B + CATALOG_SECTOR, CATALOG_SECTOR));
    reset_io();
    nor.fail_read = 2;
    CHECK(!s3_apps_erase(B + CATALOG_SECTOR, CATALOG_SECTOR));
    CHECK(!nor.invalid);
    reset_io();
    s3_apps_writable(false);
}

static void gate(void)
{
    reset_io();
    memset(disk, 0xff, sizeof disk);
    s3_official_forget();
    uint8_t other[32];
    memcpy(other, app_sha, 32);
    other[31] ^= 1;
    s3_known_t row = {.id = APP_ID, .pin = {.size = APP_SIZE}};
    for (unsigned i = 0; i < 8; ++i)
        row.pin.digest[i] = (uint32_t)app_sha[4 * i] << 24 | (uint32_t)app_sha[4 * i + 1] << 16 |
                            (uint32_t)app_sha[4 * i + 2] << 8 | app_sha[4 * i + 3];

    /* Without a list, only what the build's table names runs, and only
     * under that id. */
    CHECK_EQ(s3_gate(app_sha, APP_SIZE, APP_ID, NULL, 0, s3_official), GATE_FOREIGN);
    CHECK_EQ(s3_gate(app_sha, APP_SIZE, APP_ID, &row, 1, s3_official), GATE_OFFICIAL);
    CHECK_EQ(s3_gate(app_sha, APP_SIZE, APP_ID, &row, 1, NULL), GATE_OFFICIAL);
    CHECK_EQ(s3_gate(app_sha, APP_SIZE, "other", &row, 1, s3_official), GATE_OTHER_ID);
    CHECK_EQ(s3_gate(app_sha, APP_SIZE + 4, APP_ID, &row, 1, s3_official), GATE_FOREIGN);
    CHECK_EQ(s3_gate(other, APP_SIZE, APP_ID, &row, 1, s3_official), GATE_FOREIGN);
    CHECK(s3_known_named(&row, 1, APP_ID, APP_SIZE) && !s3_known_named(&row, 0, APP_ID, APP_SIZE));
    CHECK(!s3_known_named(&row, 1, APP_ID, APP_SIZE + 4) && !s3_known_named(&row, 1, APP_ID, 0) &&
          !s3_known_named(&row, 1, "other", APP_SIZE));
    CHECK(!s3_official_named(APP_ID, 0));

    CHECK_EQ(s3_official_offer(first_list, sizeof first_list, first_sig, sizeof first_sig),
             OFFICIAL_OK);
    CHECK_EQ(s3_gate(app_sha, APP_SIZE, APP_ID, NULL, 0, s3_official), GATE_OFFICIAL);
    CHECK(s3_gate_open(GATE_OFFICIAL));
    /* Another id in the header than the list names. */
    CHECK_EQ(s3_gate(app_sha, APP_SIZE, "other", NULL, 0, s3_official), GATE_OTHER_ID);
    CHECK(!s3_gate_open(GATE_OTHER_ID) && !s3_gate_open(GATE_FOREIGN));
    /* Other bytes or another size. */
    CHECK_EQ(s3_gate(other, APP_SIZE, APP_ID, NULL, 0, s3_official), GATE_FOREIGN);
    CHECK_EQ(s3_gate(app_sha, APP_SIZE + 4, APP_ID, NULL, 0, s3_official), GATE_FOREIGN);
    /* A row for other bytes does not stand in the list's way, nor does one
     * that gives these bytes another id. */
    row.pin.digest[0] ^= 1;
    CHECK_EQ(s3_gate(other, APP_SIZE, APP_ID, &row, 1, s3_official), GATE_FOREIGN);
    CHECK_EQ(s3_gate(app_sha, APP_SIZE, APP_ID, &row, 1, s3_official), GATE_OFFICIAL);
    row.pin.digest[0] ^= 1;
    row.id[0] ^= 1;
    CHECK_EQ(s3_gate(app_sha, APP_SIZE, APP_ID, &row, 1, s3_official), GATE_OFFICIAL);

    CHECK(s3_official_named(APP_ID, 0) && s3_official_named(APP_ID, APP_SIZE));
    CHECK(!s3_official_named(APP_ID, APP_SIZE + 4) && !s3_official_named("no-such-app", 0));
    CHECK(!nor.invalid);
}

static void opening(void)
{
    make(alpha, "alpha", SMALL, 0x11);
    make(beta, "beta", SMALL, 0x22);
    make(gamma_, "gamma", SMALL, 0x33);
    make(large, "large", LARGE, 0x55);
    /* alpha is official. beta is on no list. The list names gamma's id
     * for another package, and gamma's bytes under another id. */
    list[0] = (listed_t){alpha, SMALL, "alpha"};
    list[1] = (listed_t){large, LARGE, "large"};
    list[2] = (listed_t){beta, SMALL, "gamma"};
    list[3] = (listed_t){gamma_, SMALL, "delta"};
    list_count = 4;
    memset(part, 0xff, sizeof part);
    file_count = 0;
    card_in = true;
    put("alpha.app", alpha, SMALL);
    put("beta.app", beta, SMALL);
    put("gamma.app", gamma_, SMALL);
    put("large.app", large, LARGE);
    put("notes.txt", alpha, 10);

    s3_apps_start(&board, 50);
    CHECK_EQ(s3_apps_count(), 0);
    CHECK(s3_apps_look(work, false));
    CHECK_EQ(s3_apps_count(), 4);
    CHECK_EQ(find("none"), -1);
    library_app_t a = s3_apps_app(find("alpha"), "pl");
    CHECK(!strcmp(a.name, "Nazwa") && !strcmp(a.english, "Name") && a.icon && !a.flash);
    CHECK(!s3_apps_app(-1, "en").id && !s3_apps_app(4, "en").id);
    CHECK(!folder_open && !file_open && releases > 0);

    /* Not from an official source: listed, never copied. */
    const os_app_t *app;
    long before = programs + erases;
    CHECK_EQ(open_app("beta", &app), S3_APPS_FOREIGN);
    CHECK(!app);
    CHECK_EQ(programs + erases, before);
    /* Its id is named, but the list names its bytes under another id: it is
     * copied, refused and taken away again. */
    CHECK_EQ(open_app("gamma", &app), S3_APPS_FOREIGN);
    CHECK(!app && programs + erases > before);
    CHECK(!s3_apps_app(find("gamma"), "en").installed);
    CHECK_EQ(maps, 0);

    /* Official: copied, verified, mapped with the SHA-256 of what is in
     * flash. */
    CHECK_EQ(open_app("large", &app), S3_APPS_READY);
    CHECK(app == &mapped_app && maps == 1 && pin_of(large, LARGE));
    CHECK(mapped_at >= S3_APPS && mapped_at < S3_APPS + (PAGES - 1) * OS_APP_PAGE);
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
    CHECK(pin_of(alpha, SMALL) && saves > 0);
    CHECK(s3_apps_app(find("alpha"), "en").flash && !s3_apps_app(find("gamma"), "en").installed);
    library_cover_file_t file;
    CHECK(s3_apps_file(find("alpha"), &file) && !strcmp(file.name, "alpha.app") && file.size == SMALL);
    CHECK(s3_apps_file(find("beta"), &file) && !strcmp(file.name, "beta.app") && !s3_apps_file(-1, &file));

    /* Without the card it opens from flash and writes nothing. */
    card_in = false;
    s3_apps_start(&board, 50);
    CHECK_EQ(s3_apps_count(), 4);
    before = programs + erases;
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
    CHECK(pin_of(alpha, SMALL) && programs + erases == before);
    CHECK_EQ(open_app("beta", &app), S3_APPS_FOREIGN);

    /* While its memory is lent, the library lists and opens nothing. Then it
     * is made again from flash with the shelf it keeps there, and is the same
     * list. */
    card_in = true;
    CHECK(s3_apps_look(work, false));
    uint32_t generation = s3_apps_generation();
    page_busy = true;
    memset(state, 0xa5, sizeof state);
    CHECK_EQ(s3_apps_count(), 0);
    CHECK(!s3_apps_look(work, false));
    CHECK_EQ(s3_apps_find("alpha"), -1);
    const os_package_t *package = (const os_package_t *)(const void *)alpha;
    CHECK_EQ(s3_apps_open(0, work, &app, &package), S3_APPS_GONE);
    CHECK(!app && !package);
    CHECK_EQ(s3_apps_install(alpha, SMALL), S3_APPS_GONE);
    page_busy = false;
    ++lent;
    CHECK_EQ(s3_apps_count(), 4);
    CHECK_EQ(s3_apps_generation(), generation);
    CHECK(s3_apps_look(work, false) && s3_apps_count() == 4 && s3_apps_generation() != generation);

    /* The partition is full: alpha and large use its 5 pages. A new app
     * with its file on the card needs the card. */
    static uint8_t extra[SMALL];
    make(extra, "extra", SMALL, 0x66);
    list[2] = (listed_t){extra, SMALL, "extra"};
    card_in = true;
    put("extra.app", extra, SMALL);
    CHECK(s3_apps_look(work, false));
    card_in = false;
    CHECK_EQ(open_app("extra", &app), S3_APPS_NO_CARD);
    /* With the card, the app opened longest ago makes room. */
    card_in = true;
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
    CHECK_EQ(open_app("extra", &app), S3_APPS_READY);
    CHECK(pin_of(extra, SMALL));
    CHECK(s3_apps_app(find("alpha"), "en").flash && !s3_apps_app(find("large"), "en").flash);

    /* A changed board refuses: a write that does not read back. */
    misprogram = true;
    CHECK(open_app("large", &app) != S3_APPS_READY);
    misprogram = false;
}

/* The library, its flash and the card with alpha alone, listed. */
static void only_alpha(const uint8_t *data)
{
    memset(part, 0xff, sizeof part);
    memset(used_kept, 0, sizeof used_kept);
    file_count = 0;
    card_in = true;
    swapped = NULL;
    maps = 0;
    put("alpha.app", data, SMALL);
    ++lent;
    s3_apps_start(&board, 50);
    CHECK(s3_apps_look(work, false));
    CHECK_EQ(s3_apps_count(), 1);
}

/* The file is replaced between the look that listed it and the end of the
 * copy. */
static void replaced(void)
{
    static uint8_t other[SMALL], twin[SMALL];
    make(alpha, "alpha", SMALL, 0x11);
    list[0] = (listed_t){alpha, SMALL, "alpha"};
    list_count = 1;
    const os_app_t *app;

    /* Other bytes from the second block on: the CRC refuses the copy, and
     * the package's first word is never written. */
    make(other, "alpha", SMALL, 0x12);
    only_alpha(alpha);
    swapped = other;
    swapped_from = CATALOG_SECTOR;
    CHECK_EQ(open_app("alpha", &app), S3_APPS_GONE);
    CHECK(!app && !maps);
    for (unsigned i = 0; i < PAGES - 1; ++i)
        CHECK(memcmp(part + i * OS_APP_PAGE, alpha, 4));
    /* With the file whole again it opens. */
    swapped = NULL;
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
    CHECK(pin_of(alpha, SMALL));

    /* Other bytes with the same CRC-32: a difference that is the CRC's own
     * polynomial leaves it as it was. Only the SHA-256 of the copy in flash
     * tells the two apart. */
    static const uint8_t polynomial[] = {0x41, 0x06, 0x71, 0xdb, 0x01};
    memcpy(twin, alpha, SMALL);
    for (unsigned i = 0; i < sizeof polynomial; ++i)
        twin[CATALOG_SECTOR + 100 + i] ^= polynomial[i];
    CHECK(memcmp(twin, alpha, SMALL));
    CHECK_EQ(catalog_crc(0, twin + 16, SMALL - 16), catalog_crc(0, alpha + 16, SMALL - 16));
    only_alpha(alpha);
    swapped = twin;
    swapped_from = CATALOG_SECTOR;
    CHECK_EQ(open_app("alpha", &app), S3_APPS_FOREIGN);
    CHECK(!app && !maps);
    /* The same when the whole file was replaced before it was opened. The
     * refused copy does not stay in the way of the right file, though
     * nothing the shelf keeps tells the two files apart. */
    only_alpha(alpha);
    files[0].data = twin;
    CHECK_EQ(open_app("alpha", &app), S3_APPS_FOREIGN);
    CHECK(!app && !maps && !s3_apps_app(find("alpha"), "en").installed);
    files[0].data = alpha;
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
    CHECK(maps == 1 && pin_of(alpha, SMALL));

    /* A copy that went bad in flash is replaced from the card. */
    memcpy(part + (mapped_at - S3_APPS), twin, SMALL);
    CHECK_EQ(open_app("alpha", &app), S3_APPS_FOREIGN);
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
    CHECK(maps == 2 && pin_of(alpha, SMALL));
}

static void row(s3_known_t *to, const char *id, const uint8_t *data, uint32_t size)
{
    uint8_t d[32];
    sha(data, size, d);
    *to = (s3_known_t){.pin.size = size};
    strcpy(to->id, id);
    for (unsigned i = 0; i < 8; ++i)
        to->pin.digest[i] = (uint32_t)d[4 * i] << 24 | (uint32_t)d[4 * i + 1] << 16 |
                            (uint32_t)d[4 * i + 2] << 8 | d[4 * i + 3];
}

static void version(uint8_t *out, const char *id, const char *v, uint8_t fill)
{
    make(out, id, SMALL, fill);
    strcpy(((os_package_t *)(void *)out)->version, v);
    ((os_package_t *)(void *)out)->crc = catalog_crc(0, out + 16, SMALL - 16);
}

/* An app that is installed, when a new list or a new system comes. Both
 * versions have the same size, so only the bytes tell them apart. */
static void superseded(void)
{
    static _Alignas(4) uint8_t old[SMALL], next[SMALL], older[SMALL];
    const os_app_t *app;
    version(older, "alpha", "1.0.0", 0x10);
    version(old, "alpha", "1.1.0", 0x11);
    version(next, "alpha", "1.2.0", 0x12);
    list[0] = (listed_t){old, SMALL, "alpha"};
    list_count = 1;
    only_alpha(old);
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);

    for (int card = 1; card >= 0; --card) {
        card_in = card;
        ++lent;
        s3_apps_start(&board, 50);
        /* The next list still names it: it opens, and nothing is written. */
        list[0] = (listed_t){next, SMALL, "alpha"};
        list[1] = (listed_t){old, SMALL, "alpha"};
        list_count = 2;
        long before = programs + erases;
        CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
        CHECK(pin_of(old, SMALL));
        /* A list without it is a withdrawal: it does not open. Its bytes
         * stay until the other version is there. */
        list_count = 1;
        for (int i = 0; i < 2; ++i) {
            CHECK_EQ(open_app("alpha", &app), S3_APPS_FOREIGN);
            CHECK(s3_apps_app(find("alpha"), "en").flash);
        }
        CHECK_EQ(programs + erases, before);
        /* Taken back, it opens again. */
        list_count = 2;
        CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
        CHECK(pin_of(old, SMALL));
    }

    /* A version of nobody's from the card, of a size that is named, is copied
     * to be checked. It does not stay. */
    static _Alignas(4) uint8_t foreign[SMALL];
    version(foreign, "alpha", "1.3.0", 0x13);
    only_alpha(foreign);
    CHECK_EQ(open_app("alpha", &app), S3_APPS_FOREIGN);
    CHECK(!s3_apps_app(find("alpha"), "en").installed);
    only_alpha(old);
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
    card_in = false;

    /* A new system with no stored list and no card. Its table has the version
     * that is installed between two others. */
    static s3_known_t rows[3];
    row(&rows[0], "alpha", next, SMALL);
    row(&rows[1], "alpha", old, SMALL);
    row(&rows[2], "alpha", older, SMALL);
    s3_apps_board_t system = board;
    system.known = rows;
    system.known_count = 3;
    list_count = 0;
    ++lent;
    s3_apps_start(&system, 50);
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
    CHECK(pin_of(old, SMALL));
    /* With the newest alone it does not open, and stays all the same. */
    system.known_count = 1;
    CHECK_EQ(open_app("alpha", &app), S3_APPS_FOREIGN);
    CHECK(s3_apps_app(find("alpha"), "en").flash);
    /* But a copy that went bad goes. */
    part[mapped_at - S3_APPS + CATALOG_SECTOR + 9] ^= 1;
    CHECK_EQ(open_app("alpha", &app), S3_APPS_FOREIGN);
    CHECK(find("alpha") < 0 || !s3_apps_app(find("alpha"), "en").installed);
    ++lent;
    s3_apps_start(&board, 50);
}

/* Bytes that came over USB, with no card. */
static void installing(void)
{
    static _Alignas(4) uint8_t newer[SMALL], small[5][SMALL];
    uint8_t digest[32];
    const os_app_t *app;
    make(alpha, "alpha", SMALL, 0x11);
    make(large, "large", LARGE, 0x55);
    make(newer, "alpha", SMALL, 0x13);
    list[0] = (listed_t){alpha, SMALL, "alpha"};
    list[1] = (listed_t){large, LARGE, "large"};
    list_count = 2;
    memset(part, 0xff, sizeof part);
    card_in = false;
    file_count = 0;
    swapped = NULL;
    ++lent;
    s3_apps_start(&board, 50);
    CHECK_EQ(s3_apps_count(), 0);

    sha(alpha, SMALL, digest);
    CHECK(s3_apps_official("alpha", SMALL, digest));
    CHECK(!s3_apps_official("beta", SMALL, digest) && !s3_apps_official("alpha", SMALL - 4, digest));
    digest[31] ^= 1;
    CHECK(!s3_apps_official("alpha", SMALL, digest));

    CHECK_EQ(s3_apps_install(alpha, SMALL), S3_APPS_READY);
    CHECK_EQ(s3_apps_count(), 1);
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
    CHECK(pin_of(alpha, SMALL));
    /* The same again writes nothing. */
    long before = programs + erases;
    CHECK_EQ(s3_apps_install(alpha, SMALL), S3_APPS_READY);
    CHECK_EQ(programs + erases, before);
    /* Not on the list, or cut short: nothing is written either. */
    CHECK_EQ(s3_apps_install(newer, SMALL), S3_APPS_FOREIGN);
    CHECK_EQ(s3_apps_install(alpha, SMALL - 4), S3_APPS_FOREIGN);
    CHECK_EQ(s3_apps_install(alpha, 40), S3_APPS_GONE);
    CHECK_EQ(programs + erases, before);
    /* Another official build of the app takes its place. */
    list[2] = (listed_t){newer, SMALL, "alpha"};
    list_count = 3;
    CHECK_EQ(s3_apps_install(newer, SMALL), S3_APPS_READY);
    CHECK_EQ(s3_apps_count(), 1);
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
    CHECK(pin_of(newer, SMALL));

    /* A flash that does not take the bytes. */
    misprogram = true;
    make(small[0], "a", SMALL, 0x70);
    list[3] = (listed_t){small[0], SMALL, "a"};
    list_count = 4;
    CHECK_EQ(s3_apps_install(small[0], SMALL), S3_APPS_GONE);
    misprogram = false;
    CHECK_EQ(find("a"), -1);
    /* Large needs four pages in a row, and alpha is in the way. */
    CHECK_EQ(s3_apps_install(large, LARGE), S3_APPS_FULL);
    /* Every page of the partition but the shelf's is for apps, and with
     * all of them taken by apps that are nowhere else nothing goes. */
    static const char *const ids[] = {"a", "b", "c", "d", "e"};
    for (int i = 0; i < 5; ++i) {
        make(small[i], ids[i], SMALL, (uint8_t)(0x70 + i));
        list[3] = (listed_t){small[i], SMALL, ids[i]};
        list_count = 4;
        CHECK_EQ(s3_apps_install(small[i], SMALL), i < PAGES - 2 ? S3_APPS_READY : S3_APPS_FULL);
    }
    CHECK_EQ(s3_apps_count(), PAGES - 1);
    CHECK_EQ(find("e"), -1);
    CHECK_EQ(open_app("alpha", &app), S3_APPS_READY);
}

/* The whole of `data` in flash at the page of app `id`. */
static bool whole(const char *id, const uint8_t *data, uint32_t size)
{
    const os_package_t *p;
    int n = 0;
    bool same = false;
    for (unsigned page = 0; (p = s3_apps_next(&page));)
        if (!strcmp(p->id, id)) {
            ++n;
            same = p->size == size && !memcmp(p, data, size);
        }
    return n == 1 && same;
}

static bool unseen; /* Nothing of it is there when it begins, as from a browser. */

static s3_apps_open_t add(const uint8_t *data, uint32_t size, uint32_t piece)
{
    static _Alignas(16) uint8_t lent_to_it[S3_APPS_STATE];
    s3_apps_add_t a;
    s3_apps_lend(lent_to_it);
    const os_package_t *head = (const void *)data;
    s3_apps_open_t why = unseen ? s3_apps_add_begin(&a, head->id, size) :
                         s3_apps_add_start(&a, head, size < 4096 ? size : 4096, size);
    /* It belongs to somebody else until the end. */
    s3_apps_lend(NULL);
    memset(lent_to_it, 0xa5, sizeof lent_to_it);
    if (why)
        return why;
    for (uint32_t at = 0; at < size; at += piece)
        if (!s3_apps_add(&a, (swapped && at >= swapped_from ? swapped : data) + at, size - at < piece ? size - at : piece))
            return S3_APPS_GONE;
    s3_apps_lend(lent_to_it);
    why = s3_apps_add_end(&a);
    s3_apps_lend(NULL);
    return why;
}

/* As after a power cut: what is found in flash. */
static void reboot(void)
{
    power = -1;
    ++lent;
    s3_apps_start(&board, 50);
}

/* What the list has for an app. */
static void newest(void)
{
    static _Alignas(4) uint8_t versions[3][SMALL];
    static const char *const numbers[] = {"1.9.0", "1.10.0", "1.10.0-rc.1"};
    official_entry_t e;
    uint8_t d[32];
    for (int i = 0; i < 3; ++i) {
        make(versions[i], "alpha", SMALL, (uint8_t)(0x80 + i));
        strcpy(((os_package_t *)(void *)versions[i])->version, numbers[i]);
    }
    sha(versions[1], SMALL, d);
    for (int first = 0; first < 3; ++first) { /* In any order. */
        for (int i = 0; i < 3; ++i)
            list[i] = (listed_t){versions[(first + i) % 3], SMALL, "alpha"};
        list_count = 3;
        CHECK(s3_apps_newest("alpha", &e) && !strcmp(e.version, "1.10.0") && e.size == SMALL);
        CHECK(!strcmp(e.id, "alpha") && !memcmp(e.sha256, d, sizeof d));
    }
    CHECK(!s3_apps_newest("alph", &e) && !s3_apps_newest("", &e) && !s3_apps_newest("alpha-alpha-alpha", &e));
    unreadable = true; /* Then nothing it said counts. */
    CHECK(!s3_apps_newest("alpha", &e));
    unreadable = false;
}

/* While the Portal is open the board has no memory for the list. */
static void portal(void)
{
    static _Alignas(4) uint8_t newer[SMALL], other[SMALL], broken[SMALL], future[SMALL];
    static _Alignas(16) uint8_t own[S3_APPS_STATE];
    static uint8_t kept[sizeof part];
    make(alpha, "alpha", SMALL, 0x11);
    make(newer, "alpha", SMALL, 0x13);
    make(large, "large", LARGE, 0x55);
    make(beta, "beta", SMALL, 0x22);
    make(other, "other", SMALL, 0x33);
    make(future, "beta", SMALL, 0x44);
    ((os_package_t *)(void *)future)->api = SUMIOS_API + 1;
    memcpy(broken, newer, SMALL);
    broken[SMALL - 1] ^= 1;
    list[0] = (listed_t){alpha, SMALL, "alpha"};
    list[1] = (listed_t){large, LARGE, "large"};
    list[2] = (listed_t){newer, SMALL, "alpha"};
    list_count = 3;
    memset(part, 0xff, sizeof part);
    card_in = false;
    file_count = 0;
    swapped = NULL;
    page_busy = true;
    reboot();
    CHECK_EQ(s3_apps_count(), 0);

    CHECK_EQ(add(alpha, SMALL, 4096), S3_APPS_READY);
    CHECK_EQ(s3_apps_count(), 0);
    s3_apps_lend(own);
    CHECK(s3_apps_count() == 1 && !strcmp(s3_apps_app(find("alpha"), "pl").name, "Nazwa"));
    s3_apps_lend(NULL);
    CHECK_EQ(s3_apps_count(), 0);

    /* Refused before a byte is written. */
    long before = programs + erases;
    CHECK_EQ(add(beta, SMALL, 4096), S3_APPS_FOREIGN);
    list[3] = (listed_t){future, SMALL, "beta"};
    list_count = 4;
    CHECK_EQ(add(future, SMALL, 4096), S3_APPS_TOO_NEW);
    CHECK_EQ(add(alpha, SMALL - 4, 4096), S3_APPS_GONE);
    unseen = true;
    CHECK_EQ(add(other, SMALL, 4096), S3_APPS_FOREIGN);
    CHECK_EQ(add(alpha, SMALL - 4, 4096), S3_APPS_FOREIGN);
    CHECK_EQ(add(alpha, 0, 4096), S3_APPS_GONE);
    CHECK_EQ(add(alpha, 4 * OS_APP_PAGE + 1, 4096), S3_APPS_GONE);
    unseen = false;
    CHECK_EQ(programs + erases, before);
    const os_package_t *next = (const void *)future;
    CHECK(s3_apps_runs(next) == S3_APPS_TOO_NEW && s3_apps_runs((const void *)alpha) == S3_APPS_READY);
    /* Bytes that are not official only show at the end. */
    CHECK_EQ(add(broken, SMALL, 4096), S3_APPS_FOREIGN);
    /* The same when only the SHA-256 tells, see replaced. */
    static const uint8_t polynomial[] = {0x41, 0x06, 0x71, 0xdb, 0x01};
    memcpy(broken, newer, SMALL);
    for (unsigned i = 0; i < sizeof polynomial; ++i)
        broken[CATALOG_SECTOR + 100 + i] ^= polynomial[i];
    CHECK_EQ(add(broken, SMALL, 4096), S3_APPS_FOREIGN);
    CHECK(whole("alpha", alpha, SMALL));

    /* Cut at any change, the old version or the new one is there, whole. */
    memcpy(kept, part, sizeof part);
    long all = programs + erases;
    CHECK_EQ(add(newer, SMALL, 1000), S3_APPS_READY);
    all = programs + erases - all;
    CHECK(whole("alpha", newer, SMALL) && all > 80);
    bool new_one = false;
    for (long at = 0; at <= all; ++at) {
        memcpy(part, kept, sizeof part);
        reboot();
        power = at;
        unseen = at % 2;
        CHECK_EQ(add(newer, SMALL, 1000), at < all ? S3_APPS_GONE : S3_APPS_READY);
        unseen = false;
        reboot();
        s3_apps_lend(own);
        CHECK_EQ(s3_apps_count(), 1);
        s3_apps_lend(NULL);
        bool now = whole("alpha", newer, SMALL);
        CHECK(now || !new_one);
        CHECK(now || whole("alpha", alpha, SMALL));
        new_one = now;
    }

    /* Removed: gone or whole, never a part, and nobody else's. */
    memset(part, 0xff, sizeof part);
    reboot();
    CHECK(add(large, LARGE, 4096) == S3_APPS_READY && add(alpha, SMALL, 4096) == S3_APPS_READY);
    memcpy(kept, part, sizeof part);
    all = programs + erases;
    CHECK_EQ(add(newer, SMALL, 4096), S3_APPS_FULL); /* The old version stays until the end. */
    CHECK(s3_apps_remove("large"));
    all = programs + erases - all;
    CHECK_EQ(all, 4);
    unsigned page = 0;
    const os_package_t *left = s3_apps_next(&page);
    CHECK(left && !strcmp(left->id, "alpha") && !s3_apps_next(&page));
    for (unsigned i = 0; i < 4; ++i)
        CHECK(!*(const uint32_t *)(const void *)(part + i * OS_APP_PAGE));
    CHECK(s3_apps_remove("large") && s3_apps_remove("nobody"));
    CHECK_EQ(add(large, LARGE, 4096), S3_APPS_READY);
    for (long at = 0; at <= all; ++at) {
        memcpy(part, kept, sizeof part);
        reboot();
        power = at;
        bool gone = s3_apps_remove("large");
        reboot();
        CHECK(whole("alpha", alpha, SMALL));
        page = 0;
        left = s3_apps_next(&page);
        CHECK(!strcmp(left->id, "alpha") || whole("large", large, LARGE));
        CHECK(!gone || !strcmp(left->id, "alpha"));
    }
    memcpy(part, kept, sizeof part);
    reboot();
    misprogram = true;
    CHECK(!s3_apps_remove("large") || !whole("large", large, LARGE));
    misprogram = false;
    page_busy = false;
}

int main(void)
{
    callbacks();
    gate();
    opening();
    replaced();
    superseded();
    installing();
    newest();
    portal();
    if (!test_failures)
        printf("ok    the apps on the card: flash callbacks, gate, opening, replaced files, superseded versions, installs and the Portal's changes\n");
    TEST_END();
}
