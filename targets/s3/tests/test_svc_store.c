/* The Store on the device over the network, on host fibers, against a local
 * OpenSSL server. Under AddressSanitizer and UBSan. The signed list, the
 * installer, the library and the file system are the board's own. The card and
 * the flash are in memory.
 *
 * The list is signed with the key that is made for each build
 * (tests/device/svc_store/keys.py) and that only test builds trust. */
#include "test.h"
#include "svc_server.h"
#include "../card/apps.h"
#include "../card/files.h"
#include "../card/install.h"
#include "../card/volume.h"
#include "../drive.h"
#include "../flash.h"
#include "../svc/app_store.h"
#include "../svc/settings.h"
#include "../update/official.h"
#include "files_disk.h"
#include "../../../components/system/src/fat.h"
#include "gfx/path.h"
#include "shell/shell.h"

#define SOURCE "/Arkazzae/SumiOS/HEAD/"

/* ---- The board ------------------------------------------------------------- */

const char *os_language(void) { return "pl"; }
bool os_time(os_time_t *t) { *t = (os_time_t){.year = 2026, .month = 1, .day = 2}; return true; }
bool s3_drive_pending(void) { return false; }

/* As on the board while the network is up. */
int network_ready(void);
int network_ready(void)
{
    for (unsigned i = 0; i < 20 && !s3_fiber_cancelled() && settings.wifi; ++i) {
        if (link_online)
            return 0;
        s3_fiber_sleep(100);
    }
    return OS_OFFLINE;
}

/* The account files, which test_accounts.c has. */
static char forgotten[64], gone[64];
static bool may_forget = true, has_files;
bool settings_forget(const char *id, const os_package_t *p)
{
    (void)p;
    snprintf(forgotten, sizeof forgotten, "%s", id);
    return may_forget;
}
void settings_gone(const char *id) { snprintf(gone, sizeof gone, "%s", id); }
void s3_notify_gone(const char *id);
void s3_notify_gone(const char *id) { CHECK(!strcmp(id, gone)); }
bool settings_files(const char *id, const os_package_t *p) { (void)id; (void)p; return has_files; }

enum { PAGES = 44 };
static _Alignas(16) uint8_t part[PAGES * OS_APP_PAGE];
static uint8_t area[S3_SECTOR * 5]; /* Of the signed list. */
static bool flash_full;
static long power = -1; /* Changes until it goes in the middle of one, or -1. */
static long changes;

static unsigned powered(unsigned n)
{
    ++changes;
    if (power < 0)
        return n;
    if (!power)
        return 0;
    return --power ? n : n / 2;
}

static bool part_read(uint32_t at, void *to, unsigned n)
{
    REQUIRE(at % 4 == 0 && n % 4 == 0 && n <= S3_PAGE && at + n <= sizeof part);
    memcpy(to, part + at, n);
    return true;
}

static bool part_program(uint32_t at, const void *bytes, unsigned n)
{
    REQUIRE(at % 4 == 0 && n % 4 == 0 && n && n <= S3_PAGE - at % S3_PAGE && at + n <= sizeof part);
    unsigned written = flash_full ? 0 : powered(n);
    for (unsigned i = 0; i < written; ++i)
        part[at + i] &= ((const uint8_t *)bytes)[i];
    return written == n;
}

static bool part_erase(uint32_t at)
{
    REQUIRE(at % S3_SECTOR == 0 && at < sizeof part);
    unsigned erased = flash_full ? 0 : powered(S3_SECTOR);
    memset(part + at, 0xff, erased);
    return erased == S3_SECTOR;
}

static uint32_t in_area(uint32_t at, unsigned n)
{
    REQUIRE(at >= OFFICIAL_AREA && at + n <= OFFICIAL_AREA + sizeof area);
    return at - OFFICIAL_AREA;
}
static bool area_read(uint32_t at, void *to, unsigned n) { memcpy(to, area + in_area(at, n), n); return true; }
static bool area_program(uint32_t at, const void *bytes, unsigned n)
{
    for (unsigned i = 0; i < n; ++i)
        area[in_area(at, n) + i] &= ((const uint8_t *)bytes)[i];
    return true;
}
static bool area_erase(uint32_t at) { memset(area + in_area(at, S3_SECTOR), 0xff, S3_SECTOR); return true; }
const official_io_t s3_official_io = {area_read, area_program, area_erase};

/* A fiber never gets the board's own memory for the library, see page_free in
 * app_host.c. */
static _Alignas(16) uint8_t library_memory[S3_APPS_STATE];
static void *memory(void) { return s3_fiber_self() ? NULL : library_memory; }

static const os_app_t running = {.api = SUMIOS_API};
static const os_app_t *map(const image_t *pin, uint32_t at) { (void)pin; (void)at; return &running; }

/* The one build from outside that the owner allowed, if any. */
static const uint8_t *permitted;
static bool allowed(const uint8_t *sha256)
{
    if (!permitted || !sha256)
        return permitted;
    uint8_t d[32];
    s3_sha256_t h;
    s3_sha256_begin(&h);
    s3_sha256_add(&h, permitted, ((const os_package_t *)(const void *)permitted)->size);
    s3_sha256_end(&h, d);
    return !memcmp(d, sha256, sizeof d);
}

static const s3_apps_board_t board = {
    .flash = {part, PAGES, part_read, part_program, part_erase}, .map = map,
    .listed = s3_official, .named = s3_official_named, .memory = memory,
    .each = s3_official_each, .allowed = allowed,
};

/* ---- Packages and what the source says of them ----------------------------- */

enum { PACKAGE = 20000 };
static uint8_t bytes_of[70][PACKAGE];
static unsigned made;

/* A package that the library takes. */
static uint8_t *make(const char *id, const char *v, uint32_t size, unsigned api)
{
    REQUIRE(made < 70 && size <= PACKAGE);
    uint8_t *to = bytes_of[made++];
    static const uint8_t icon[] = {
        GFX_PATH_MOVE << 6 | 1, 10, 10, GFX_PATH_LINE << 6 | 2, 200, 10, 100, 200, GFX_PATH_END};
    os_package_t p = {
        .magic = OS_PACKAGE_MAGIC, .format = OS_PACKAGE_FORMAT, .header = sizeof p, .size = size,
        .api = (uint16_t)api, .needs = 3, .app = OS_APP_DATA + 160, .icon = sizeof p, .code = 192, .code_end = size,
    };
    snprintf(p.id, sizeof p.id, "%s", id);
    snprintf(p.name, sizeof p.name, "%s", id);
    snprintf(p.version, sizeof p.version, "%s", v);
    memset(to, 0x40 + (v[0] * 7 + v[2] * 3 + v[strlen(v) - 1]) % 128, size);
    memcpy(to, &p, sizeof p);
    memcpy(to + sizeof p, icon, sizeof icon);
    ((os_package_t *)(void *)to)->crc = catalog_crc(0, to + 16, size - 16);
    return to;
}

/* The base64 of that icon. */
#define ICON "\"QQoKgsgKZMgA\""

static char index_text[64 * 1024], list_text[OFFICIAL_MAX + 1], (*list_lines)[128];
static unsigned line_count;
static uint32_t number = 1;
static char index_apps[60 * 1024];

static void nothing(void)
{
    index_apps[0] = 0;
    line_count = made = 0;
}

static int by_text(const void *a, const void *b) { return strcmp(a, b); }

static void on_list(const char *id, const char *v, uint32_t size, const uint8_t *data)
{
    uint8_t d[32];
    char sha[65];
    sha256(data, size, d);
    hex(sha, d, 32);
    snprintf(list_lines[line_count++], sizeof *list_lines, "app %s %s %u %s\n", id, v, (unsigned)size, sha);
}

/* A version as sumios.json has it. */
static const char *says(const char *v, unsigned api, uint32_t size, const uint8_t *data, const char *file)
{
    static char text[8][512];
    static unsigned next;
    char *to = text[next++ % 8], sha[65];
    uint8_t d[32];
    sha256(data, size, d);
    hex(sha, d, 32);
    snprintf(to, sizeof *text,
             "{\"version\":\"%s\",\"api\":%u,\"size\":%u,\"sha256\":\"%s\",\"file\":\"%s\",\"icon\":[" ICON "],"
             "\"network\":{\"hosts\":[\"a.example.com\"]},\"sources\":\"00\"}",
             v, api, (unsigned)size, sha, file);
    return to;
}

static void in_index(const char *id, const char *more, const char *versions)
{
    size_t n = strlen(index_apps);
    n += snprintf(index_apps + n, sizeof index_apps - n,
                  "%s{\"id\":\"%s\",\"name\":\"The %s\",\"group\":\"none\",%s\"versions\":[%s]}", n ? "," : "", id, id,
                  more, versions);
    REQUIRE(n < sizeof index_apps);
}

static uint8_t list_signature[OFFICIAL_SIGNATURE];

static void sign_list(void)
{
    qsort(list_lines, line_count, sizeof *list_lines, by_text);
    size_t n = snprintf(list_text, sizeof list_text, "sumios-apps 1 %u\n", (unsigned)number);
    for (unsigned i = 0; i < line_count; ++i)
        n += snprintf(list_text + n, sizeof list_text - n, "%s", list_lines[i]);
    REQUIRE(n <= OFFICIAL_MAX);
    uint8_t digest[32];
    sha256(list_text, n, digest);
    list_signature[0] = 1;
    list_signature[1] = (uint8_t)key_index;
    sign(digest, list_signature + 2);
}

static resource_t *index_at, *list_at, *signature_at;

/* The three files as they are now, under a new number of the list. */
static void publish(void)
{
    ++number;
    sign_list();
    snprintf(index_text, sizeof index_text, "{\"format\":1,\"name\":\"Test\",\"apps\":[%s]}", index_apps);
    serve_clear();
    index_at = serve(SOURCE "sumios.json", 200, index_text, strlen(index_text));
    list_at = serve(SOURCE "updates/sumios-apps.list", 200, list_text, strlen(list_text));
    signature_at = serve(SOURCE "updates/sumios-apps.list.sig", 200, list_signature, sizeof list_signature);
}

/* One app with one version, everywhere the same. */
static uint8_t *simple(const char *id, const char *v)
{
    uint8_t *data = make(id, v, PACKAGE, SUMIOS_API);
    char file[64];
    snprintf(file, sizeof file, "store/%s/%s.app", id, v);
    on_list(id, v, PACKAGE, data);
    in_index(id, "", says(v, SUMIOS_API, PACKAGE, data, file));
    return data;
}

static resource_t *package(const char *id, const char *v, const uint8_t *data)
{
    char path[128];
    snprintf(path, sizeof path, SOURCE "store/%s/%s.app", id, v);
    return serve(path, 200, data, PACKAGE);
}

/* ---- The device ------------------------------------------------------------- */

static void *room;
static link_store_t seen;

static link_store_t now_(void)
{
    svc_store_facts(&seen);
    return seen;
}

/* As after a start, with this card or none. */
static void device(bool card)
{
    if (room)
        REQUIRE(svc_store_close());
    volume_release();
    memset(part, 0xff, sizeof part);
    files_fixture(true);
    model.disconnected = !card;
    s3_apps_start(&board, 200);
    /* The room ends exactly where its size says. */
    free(room);
    REQUIRE(!posix_memalign(&room, 16, SVC_STORE_ROOM));
    memset(room, 0xa5, SVC_STORE_ROOM);
}

static link_store_t show(const char *language)
{
    svc_store_look(room, language);
    CHECK_EQ(now_().state, LINK_STORE_CONNECTING);
    drive(NULL);
    return now_();
}

static link_store_t look(void) { return show("pl"); }

static const link_app_t *offer(const char *id)
{
    link_store_t f = now_();
    for (unsigned i = 0; f.apps && i < f.count; ++i)
        if (!strcmp(f.apps[i].id, id))
            return &f.apps[i];
    return NULL;
}

static int state_of(const char *id)
{
    const link_app_t *a = offer(id);
    return a ? a->state : -1;
}

static link_store_t install(const char *id, void (*poke)(void))
{
    const link_app_t *a = offer(id);
    REQUIRE(a);
    svc_store_install((unsigned)(a - now_().apps), now_().token);
    drive(poke);
    return now_();
}

static link_store_t take(const char *id)
{
    const link_app_t *a = offer(id);
    REQUIRE(a);
    svc_store_remove((unsigned)(a - now_().apps), now_().token);
    drive(NULL);
    return now_();
}

/* The version in flash, with every byte of it right. */
static const char *in_flash(const char *id)
{
    const os_package_t *p;
    for (unsigned page = 0; (p = s3_apps_next(&page));)
        if (!strcmp(p->id, id)) {
            for (unsigned i = 0; i < made; ++i)
                if (!memcmp(p, bytes_of[i], p->size))
                    return p->version;
            return "damaged";
        }
    return "";
}

/* The files of the app on the card, all of them whole. */
static unsigned on_card(const char *id, char version[16])
{
    static uint8_t data[PACKAGE + 1];
    os_entry_t e;
    char path[sizeof "/apps/" + sizeof e.name];
    unsigned n = 0;
    version[0] = 0;
    os_folder_t *f = os_folder_open("/apps");
    while (f && os_folder_next(f, &e)) {
        snprintf(path, sizeof path, "/apps/%s", e.name);
        os_file_t *file = os_open(path, OS_READ);
        size_t size = file ? os_read(file, data, sizeof data) : 0;
        if (file)
            os_close(file);
        const os_package_t *p = (const void *)data;
        if (size < sizeof *p || strcmp(p->id, id))
            continue;
        bool whole = false;
        for (unsigned i = 0; i < made; ++i)
            whole |= size == p->size && !memcmp(data, bytes_of[i], size);
        CHECK(whole);
        ++n;
        memcpy(version, p->version, 16);
    }
    if (f)
        os_folder_close(f);
    return n;
}

/* All the open files are there again. */
static void all_closed(void)
{
    os_file_t *f[FILES_OPEN];
    if (model.disconnected)
        return;
    for (unsigned i = 0; i < FILES_OPEN; ++i)
        CHECK((f[i] = s3_temp_open()) != NULL);
    for (unsigned i = 0; i < FILES_OPEN; ++i)
        if (f[i])
            os_close(f[i]);
    s3_files_release();
}

#define FAILED(facts, reason)                   \
    do {                                        \
        link_store_t f_ = facts;                \
        CHECK_EQ(f_.state, LINK_STORE_FAILED);  \
        CHECK_EQ(f_.why, reason);               \
    } while (0)

/* ---- Who says what may run --------------------------------------------------- */

static void offers(void)
{
    nothing();
    device(false);
    simple("level", "1.1.0");
    /* Newest for this system, though the index has it last and a newer one
     * needs a newer system. */
    uint8_t *a = make("clock", "1.2.0", PACKAGE, SUMIOS_API), *b = make("clock", "1.10.0", PACKAGE, SUMIOS_API),
            *c = make("clock", "2.0.0", PACKAGE, SUMIOS_API + 1), *d = make("clock", "1.0.0", PACKAGE, SUMIOS_API - 1);
    on_list("clock", "1.2.0", PACKAGE, a);
    on_list("clock", "1.10.0", PACKAGE, b);
    on_list("clock", "2.0.0", PACKAGE, c);
    on_list("clock", "1.0.0", PACKAGE, d);
    char versions[2100];
    snprintf(versions, sizeof versions, "%s,%s,%s,%s",
             says("2.0.0", SUMIOS_API + 1, PACKAGE, c, "store/clock/2.0.0.app"),
             says("1.2.0", SUMIOS_API, PACKAGE, a, "store/clock/1.2.0.app"),
             says("1.0.0", SUMIOS_API - 1, PACKAGE, d, "store/clock/1.0.0.app"),
             says("1.10.0", SUMIOS_API, PACKAGE, b, "store/clock/1.10.0.app"));
    in_index("clock",
             "\"names\":{\"pl\":\"Zegar\",\"de\":\"Uhr\"},"
             "\"summary\":\"The time in other cities, a timer, a stopwatch and Pomodoro\",", versions);
    /* None for this system. */
    uint8_t *e = make("radio", "3.0.0", PACKAGE, SUMIOS_API + 1), *g = make("radio", "2.0.0", PACKAGE, SUMIOS_API - 1);
    on_list("radio", "3.0.0", PACKAGE, e);
    on_list("radio", "2.0.0", PACKAGE, g);
    snprintf(versions, sizeof versions, "%s,%s", says("2.0.0", SUMIOS_API - 1, PACKAGE, g, "store/radio/2.0.0.app"),
             says("3.0.0", SUMIOS_API + 1, PACKAGE, e, "store/radio/3.0.0.app"));
    in_index("radio", "\"summary\":\"My own words\",\"author\":\"KikyTokamuro\",", versions);
    publish();

    link_store_t f = look();
    CHECK_EQ(f.state, LINK_STORE_READY);
    CHECK_EQ(f.count, 3);
    CHECK(f.token && f.apps);
    const link_app_t *o = offer("clock");
    REQUIRE(o);
    CHECK_EQ(o->state, LINK_APP_NEW);
    CHECK(!strcmp(o->version, "1.10.0") && !o->have[0] && !o->card && o->api == SUMIOS_API && o->size == PACKAGE);
    CHECK(o->newer_system && !o->incompatible);
    CHECK(!strcmp(o->name, "Zegar") && !strncmp(o->summary, "Czas w innych miastach", 22));
    CHECK(o->icon && !memcmp(o->icon, a + sizeof(os_package_t), 9));
    o = offer("radio");
    REQUIRE(o);
    CHECK(o->state == LINK_APP_TOO_NEW && !strcmp(o->version, "3.0.0") && !strcmp(o->summary, "My own words"));
    CHECK(!strcmp(o->author, "KikyTokamuro") && !offer("clock")->author[0]);
    CHECK(!strcmp(offer("level")->name, "The level"));
    /* What does not run here does not install, whatever asks. */
    unsigned before = shared->requests;
    f = install("radio", NULL);
    FAILED(f, LINK_STORE_STOPPED);
    CHECK_EQ(shared->requests, before);

    show("ru");
    CHECK(!strcmp(offer("clock")->name, "The clock") &&
          !strcmp(offer("clock")->summary, "Мировое время, таймер, секундомер и Pomodoro."));
    CHECK(!strcmp(offer("radio")->summary, "My own words"));

    /* A name from the index and a translated summary. English keeps the source. */
    show("de");
    CHECK(!strcmp(offer("clock")->name, "Uhr") &&
          !strcmp(offer("clock")->summary, "Weltuhr, Timer, Stoppuhr und Pomodoro"));
    show("en");
    CHECK(!strcmp(offer("clock")->name, "The clock") && !strncmp(offer("clock")->summary, "The time", 8));
}

/* One of the four differs, so there is no such offer. The others stay. */
static void disagreement(void)
{
    static const char *const bad_files[] = {
        "https://example.com/snake.app", "http://example.com/a", "/store/snake.app", "../other/HEAD/store/snake.app",
        "store/../../../x.app", "//example.com/a.app", "store/snake.app?x", "", "store/sn%61ke.app",
        "store/snake/1.0.1.app", "store/snakes/1.0.0.app", "store/snake/1.0.0.app ",
    };
    enum { ID, VERSION, SIZE, SHA, FILES, KINDS = FILES + sizeof bad_files / sizeof *bad_files };
    for (unsigned kind = 0; kind < KINDS; ++kind) {
        nothing();
        device(false);
        simple("level", "1.1.0");
        uint8_t *a = make("snake", "1.0.0", PACKAGE, SUMIOS_API), *b = make("snake", "1.0.0", PACKAGE, SUMIOS_API);
        b[PACKAGE - 1] ^= 1;
        on_list(kind == ID ? "snakes" : "snake", "1.0.0", PACKAGE, a);
        if (kind == ID) /* The list knows the app too, but not with these bytes. */
            on_list("snake", "0.9.0", PACKAGE, b);
        in_index("snake", "", says(kind == VERSION ? "1.0.1" : "1.0.0", SUMIOS_API,
                                   kind == SIZE ? PACKAGE - 1 : PACKAGE, kind == SHA ? b : a,
                                   kind >= FILES ? bad_files[kind - FILES] : "store/snake/1.0.0.app"));
        if (kind == SIZE) { /* With the checksum of the list, so only the size differs. */
            char *at = strstr(index_apps, "\"id\":\"snake\"");
            uint8_t digest[32];
            char sha[65];
            sha256(a, PACKAGE, digest);
            hex(sha, digest, 32);
            memcpy(strstr(at, "\"sha256\":\"") + 10, sha, 64);
        }
        simple("tuner", "1.0.0");
        publish();
        link_store_t f = look();
        CHECK_EQ(f.state, LINK_STORE_READY);
        CHECK_EQ(f.count, 2);
        CHECK(!offer("snake") && !offer("snakes") && state_of("level") == LINK_APP_NEW && state_of("tuner") == LINK_APP_NEW);
        if (test_failures)
            printf("disagreement %u\n", kind);
    }

    /* The same id twice: which one is meant is not known. */
    for (unsigned times = 2; times <= 3; ++times) {
        nothing();
        device(false);
        simple("level", "1.1.0");
        uint8_t *a = simple("snake", "1.0.0");
        for (unsigned i = 1; i < times; ++i)
            in_index("snake", "", says("1.0.0", SUMIOS_API, PACKAGE, a, "store/snake/1.0.0.app"));
        /* And some that are broken, or that the list does not know. */
        in_index("Bad!", "", says("1.0.0", SUMIOS_API, PACKAGE, a, "store/snake/1.0.0.app"));
        in_index("nobody", "", says("1.0.0", SUMIOS_API, PACKAGE, a, "store/snake/1.0.0.app"));
        publish();
        link_store_t f = look();
        CHECK_EQ(f.state, LINK_STORE_READY);
        CHECK_EQ(f.count, 1);
        CHECK(offer("level") && !offer("snake"));
    }

    /* An app without a name, and one whose icon is no picture. */
    nothing();
    device(false);
    simple("level", "1.1.0");
    simple("snake", "1.0.0");
    char *name = strstr(index_apps, "\"name\":\"The level\"");
    memcpy(name, "\"none\"", 6);
    memcpy(strstr(name, "QQoKgsgK"), "AAAAAAAA", 8);
    memcpy(strstr(strstr(index_apps, "\"id\":\"snake\""), "QQoKgsgK"), "AAAAAAAA", 8);
    publish();
    CHECK_EQ(look().count, 1);
    CHECK(offer("snake") && !offer("snake")->icon);
}

/* An app without an author is official, so a broken one is no offer. */
static void authors(void)
{
    static const struct {
        const char *json;
        bool good;
    } all[] = {
        {"\"author\":\"Zażółć gęślą jaźń Olaa\",", true}, /* 31 bytes. */
        {"\"author\":\"Zażółć gęślą jaźń Olaaa\",", false},
        {"\"author\":\"\",", false},
        {"\"author\":null,", false},
        {"\"author\":7,", false},
        {"\"author\":[\"Ola\"],", false},
        {"\"author\":{\"pl\":\"Ola\"},", false},
        {"\"author\":\"Ola\",\"author\":\"Ala\",", false},
    };
    for (unsigned i = 0; i < sizeof all / sizeof *all; ++i) {
        nothing();
        device(false);
        simple("level", "1.1.0");
        uint8_t *a = make("snake", "1.0.0", PACKAGE, SUMIOS_API);
        on_list("snake", "1.0.0", PACKAGE, a);
        in_index("snake", all[i].json, says("1.0.0", SUMIOS_API, PACKAGE, a, "store/snake/1.0.0.app"));
        publish();
        CHECK_EQ(look().count, 1 + all[i].good);
        CHECK(offer("level") && !offer("level")->author[0]);
        const link_app_t *o = offer("snake");
        CHECK(!o == !all[i].good && (!o || strlen(o->author) == 31));
    }
}

/* The list alone says it, and only with its signature. */
static void lists(void)
{
    nothing();
    device(false);
    uint8_t *a = simple("level", "1.1.0");
    memset(area, 0xff, sizeof area);
    s3_official_forget();

    /* None yet, and one that does not come. */
    publish();
    list_at->status = 404;
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    publish();
    signature_at->status = 404;
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    CHECK_EQ(s3_official_sequence(), 0);
    /* Signed by nobody, cut, and changed. */
    publish();
    shared->bodies[signature_at->at + 40] ^= 1;
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    publish();
    list_at->size -= 1;
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    publish();
    shared->bodies[list_at->at + 30] ^= 1;
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    /* Signed, but no list. */
    list_lines[line_count++][0] = '\n', list_lines[line_count - 1][1] = 0;
    publish();
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    memmove(list_lines, list_lines + 1, sizeof *list_lines);
    --line_count;
    CHECK_EQ(s3_official_sequence(), 0);

    publish();
    package("level", "1.1.0", a);
    CHECK_EQ(look().state, LINK_STORE_READY);
    CHECK_EQ(s3_official_sequence(), number);
    CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);
    /* The same again, then one from before, as from a cache on the way. */
    --number;
    publish();
    CHECK_EQ(look().state, LINK_STORE_READY);
    uint32_t kept = number;
    number -= 2;
    nothing();
    simple("level", "1.1.0");
    simple("snake", "1.0.0");
    publish();
    link_store_t f = look();
    CHECK_EQ(f.state, LINK_STORE_READY);
    CHECK_EQ(s3_official_sequence(), kept);
    CHECK(state_of("level") == LINK_APP_INSTALLED && !offer("snake"));
    /* The same number with other lines is no list to go by. */
    number = kept - 1;
    publish();
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    CHECK_EQ(s3_official_sequence(), kept);
    /* What is installed is as it was, whatever the source said. */
    CHECK(!strcmp(in_flash("level"), "1.1.0"));

    /* The index: missing, no JSON, another format, cut. The signed list is
     * newer each time and counts. */
    number = kept;
    publish();
    index_at->status = 404;
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    publish();
    index_at->size -= 1;
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    publish();
    shared->bodies[index_at->at + 10] = '2';
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    publish();
    index_at->cut = index_at->size / 2;
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    CHECK(!now_().apps && !now_().count);
    link_online = false;
    CHECK_EQ(look().state, LINK_STORE_OFFLINE);
    link_online = true;
    settings.wifi = false;
    CHECK_EQ(look().state, LINK_STORE_OFFLINE);
    settings.wifi = true;
    publish();
    CHECK_EQ(look().state, LINK_STORE_READY);
}

/* ---- Installing --------------------------------------------------------------- */

static void from_one_to_the_next(bool card)
{
    char v[16];
    nothing();
    device(card);
    uint8_t *old = simple("level", "1.1.0");
    publish();
    package("level", "1.1.0", old);
    CHECK_EQ(look().state, LINK_STORE_READY);
    CHECK(offer("level")->card == card);
    link_store_t f = install("level", NULL);
    CHECK_EQ(f.state, LINK_STORE_DONE);
    CHECK_EQ(f.done, PACKAGE);
    CHECK(state_of("level") == LINK_APP_INSTALLED && !strcmp(offer("level")->have, "1.1.0"));
    CHECK(offer("level")->card == card);
    CHECK(!strcmp(in_flash("level"), "1.1.0"));
    CHECK_EQ(on_card("level", v), card);
    CHECK(s3_apps_find("level") >= 0); /* The launcher has it. */
    all_closed();
    /* There already. */
    unsigned before = shared->requests;
    FAILED(install("level", NULL), LINK_STORE_STOPPED);
    CHECK_EQ(shared->requests, before);

    /* A new SDK slot, with the same API. Still open the version here,
     * and offer an unrelated compatible app without downloading this one. */
    nothing();
    old = make("level", "1.1.0", PACKAGE, SUMIOS_API);
    on_list("level", "1.1.0", PACKAGE, old);
    uint8_t *future = make("level", "2.0.0", PACKAGE, SUMIOS_API);
    os_package_t *head = (void *)future;
    head->needs = 201;
    head->crc = catalog_crc(0, future + 16, PACKAGE - 16);
    on_list("level", "2.0.0", PACKAGE, future);
    char row[600];
    snprintf(row, sizeof row, "{\"needs\":201,%s",
             says("2.0.0", SUMIOS_API, PACKAGE, future, "store/level/2.0.0.app") + 1);
    in_index("level", "", row);
    simple("timer", "1.0.0");
    publish();
    CHECK_EQ(look().state, LINK_STORE_READY);
    CHECK(offer("level")->incompatible && state_of("level") == LINK_APP_INSTALLED);
    CHECK_EQ(state_of("timer"), LINK_APP_NEW);
    before = shared->requests;
    FAILED(install("level", NULL), LINK_STORE_STOPPED);
    CHECK_EQ(shared->requests, before);
    CHECK(!strcmp(in_flash("level"), "1.1.0"));

    /* An update, and the file before it goes. */
    nothing();
    make("level", "1.1.0", PACKAGE, SUMIOS_API);
    uint8_t *next = simple("level", "1.2.0");
    publish();
    package("level", "1.2.0", next);
    CHECK_EQ(look().state, LINK_STORE_READY);
    const link_app_t *a = offer("level");
    CHECK(a->state == LINK_APP_UPDATE && !strcmp(a->have, "1.1.0") && !strcmp(a->version, "1.2.0") && a->card == card);
    CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);
    CHECK(!strcmp(in_flash("level"), "1.2.0"));
    CHECK_EQ(on_card("level", v), card);
    CHECK(!card || !strcmp(v, "1.2.0"));

    /* A list with older versions never takes it back. */
    nothing();
    make("level", "1.2.0", PACKAGE, SUMIOS_API);
    old = simple("level", "1.1.0");
    publish();
    package("level", "1.1.0", old);
    CHECK_EQ(look().state, LINK_STORE_READY);
    a = offer("level");
    CHECK(a && a->state == LINK_APP_INSTALLED && !strcmp(a->have, "1.2.0"));
    before = shared->requests;
    FAILED(install("level", NULL), LINK_STORE_STOPPED);
    CHECK_EQ(shared->requests, before);
    CHECK(!strcmp(in_flash("level"), "1.2.0"));

    /* Gone, with its account first. */
    forgotten[0] = gone[0] = 0;
    may_forget = false;
    FAILED(take("level"), LINK_STORE_CARD_ERROR);
    CHECK(!strcmp(in_flash("level"), "1.2.0") && on_card("level", v) == card && !gone[0]);
    may_forget = true;
    CHECK_EQ(take("level").state, LINK_STORE_DONE);
    CHECK(!strcmp(forgotten, "level") && !strcmp(gone, "level"));
    CHECK(!in_flash("level")[0] && !on_card("level", v));
    a = offer("level");
    CHECK(a->state == LINK_APP_NEW && !a->have[0] && a->card == card);
    CHECK(s3_apps_find("level") < 0);
    all_closed();
    /* And back, from the same page. */
    CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);
    CHECK(!strcmp(in_flash("level"), "1.1.0"));
}

static s3_apps_open_t opens(const char *id)
{
    static _Alignas(16) uint8_t work[S3_APPS_WORK];
    const os_app_t *app;
    const os_package_t *p;
    return s3_apps_open(s3_apps_find(id), work, &app, &p);
}

/* A newer list comes, and the app that is installed has the size of the one
 * that follows it. `named`: the list still has the old version. */
static void superseded(bool card, bool named)
{
    nothing();
    device(card);
    uint8_t *old = simple("level", "1.1.0");
    publish();
    package("level", "1.1.0", old);
    look();
    CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);
    CHECK_EQ(opens("level"), S3_APPS_READY);

    nothing();
    old = make("level", "1.1.0", PACKAGE, SUMIOS_API);
    if (named)
        on_list("level", "1.1.0", PACKAGE, old);
    uint8_t *next = simple("level", "1.2.0");
    publish();
    package("level", "1.2.0", next);
    CHECK_EQ(look().state, LINK_STORE_READY);
    CHECK_EQ(opens("level"), named ? S3_APPS_READY : S3_APPS_FOREIGN);
    CHECK(!strcmp(in_flash("level"), "1.1.0"));
    /* The update is there either way, also after that open. */
    CHECK_EQ(look().state, LINK_STORE_READY);
    const link_app_t *a = offer("level");
    CHECK(a && a->state == LINK_APP_UPDATE && !strcmp(a->have, "1.1.0") && !strcmp(a->version, "1.2.0"));
    CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);
    CHECK_EQ(opens("level"), S3_APPS_READY);
    CHECK(!strcmp(in_flash("level"), "1.2.0"));
}

static resource_t *level_at;
static long untouched; /* `changes` before an install. */

static void stop_midway(void)
{
    if (now_().done >= PACKAGE / 2)
        svc_store_stop();
}
static void close_midway(void)
{
    if (now_().done >= PACKAGE / 2 && svc_store_open()) {
        CHECK(svc_store_close());
        CHECK(!svc_store_open() && !svc_store_busy() && now_().state == LINK_STORE_CLOSED && !now_().apps);
        memset(room, 0x5a, SVC_STORE_ROOM); /* Somebody else has it now. */
    }
}
static void stop_while_writing(void)
{
    if (now_().state == LINK_STORE_WRITING)
        svc_store_stop();
}
static void pull_midway(void) { model.disconnected |= now_().done >= PACKAGE / 2; }
static void close_while_copying(void)
{
    if (now_().state == LINK_STORE_WRITING && changes > untouched)
        CHECK(svc_store_close());
}

/* 1.1.0 is there and 1.2.0 is offered. */
static void before_update(bool card)
{
    nothing();
    device(card);
    uint8_t *old = simple("level", "1.1.0");
    publish();
    package("level", "1.1.0", old);
    REQUIRE(look().state == LINK_STORE_READY && install("level", NULL).state == LINK_STORE_DONE);
    index_apps[0] = 0;
    uint8_t *next = simple("level", "1.2.0");
    publish();
    level_at = package("level", "1.2.0", next);
    REQUIRE(look().state == LINK_STORE_READY && state_of("level") == LINK_APP_UPDATE);
}

/* Nothing half: the version before is there, and the next try works. */
static void still(bool card)
{
    char v[16];
    CHECK(!strcmp(in_flash("level"), "1.1.0"));
    if (card) {
        CHECK_EQ(on_card("level", v), 1);
        CHECK(!strcmp(v, "1.1.0"));
    }
    all_closed();
    level_at->cut = 0;
    level_at->status = 200;
    level_at->stall_ms = 0;
    if (!svc_store_open() || now_().state < LINK_STORE_READY)
        REQUIRE(look().state == LINK_STORE_READY);
    CHECK_EQ(state_of("level"), LINK_APP_UPDATE);
    CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);
    CHECK(!strcmp(in_flash("level"), "1.2.0"));
    CHECK_EQ(on_card("level", v), card);
}

static void failures(bool card)
{
    before_update(card);
    shared->bodies[level_at->at + 15000] ^= 1;
    FAILED(install("level", NULL), LINK_STORE_DAMAGED);
    shared->bodies[level_at->at + 15000] ^= 1;
    still(card);
    /* Another version under that address, which is on the list as well. */
    before_update(card);
    memcpy(shared->bodies + level_at->at, bytes_of[0], PACKAGE);
    unsigned long wrote = (unsigned long)changes;
    FAILED(install("level", NULL), LINK_STORE_DAMAGED);
    CHECK_EQ((long)wrote, changes); /* Known from its first bytes. */
    memcpy(shared->bodies + level_at->at, bytes_of[1], PACKAGE);
    still(card);

    /* The list and the index have the bytes of another app under this id. */
    nothing();
    device(card);
    uint8_t *snake = make("snake", "1.0.0", PACKAGE, SUMIOS_API);
    on_list("level", "1.0.0", PACKAGE, snake);
    in_index("level", "", says("1.0.0", SUMIOS_API, PACKAGE, snake, "store/level/1.0.0.app"));
    publish();
    package("level", "1.0.0", snake);
    CHECK_EQ(look().state, LINK_STORE_READY);
    FAILED(install("level", NULL), LINK_STORE_DAMAGED);
    CHECK(!in_flash("snake")[0] && !in_flash("level")[0]);

    before_update(card);
    level_at->cut = PACKAGE / 2;
    FAILED(install("level", NULL), LINK_STORE_CUT);
    still(card);
    before_update(card);
    level_at->size = PACKAGE - 4096; /* An end, but too early. */
    FAILED(install("level", NULL), LINK_STORE_CUT);
    level_at->size = PACKAGE;
    still(card);
    before_update(card);
    level_at->size = PACKAGE + 1;
    FAILED(install("level", NULL), LINK_STORE_DAMAGED);
    level_at->size = PACKAGE;
    still(card);
    before_update(card);
    level_at->status = 404;
    FAILED(install("level", NULL), LINK_STORE_DAMAGED);
    still(card);
    before_update(card);
    level_at->status = 500;
    FAILED(install("level", NULL), LINK_STORE_CUT);
    still(card);
    before_update(card);
    link_online = false;
    FAILED(install("level", NULL), LINK_STORE_CUT);
    link_online = true;
    still(card);

    before_update(card);
    FAILED(install("level", stop_midway), LINK_STORE_STOPPED);
    still(card);
    before_update(card);
    FAILED(install("level", stop_while_writing), LINK_STORE_STOPPED);
    still(card);
    before_update(card);
    install("level", close_midway);
    CHECK_EQ(now_().state, LINK_STORE_CLOSED);
    still(card);
    /* During a wait for the first byte. */
    before_update(card);
    level_at->stall_ms = 1500;
    svc_store_install(0, now_().token);
    for (int i = 0; i < 40; ++i) {
        svc_tasks_step(virtual_ms += 10);
        usleep(2000);
    }
    CHECK(svc_store_busy());
    svc_store_stop();
    CHECK(!svc_store_busy());
    FAILED(now_(), LINK_STORE_STOPPED);
    drive(NULL);
    still(card);

    /* A choice from a list that no longer shows, and one of nothing. */
    before_update(card);
    unsigned before = shared->requests;
    svc_store_install(0, now_().token + 1);
    FAILED(now_(), LINK_STORE_STOPPED);
    svc_store_install(1, now_().token);
    svc_store_remove(0, now_().token + 1);
    CHECK(!svc_store_busy());
    CHECK_EQ(shared->requests, before);
    still(card);
}

/* Leaves about `kb` free. */
static void fill_card(uint32_t kb)
{
    static const uint8_t block[1024];
    uint32_t left = 0, total;
    CHECK(os_space(&left, &total));
    os_file_t *f = os_open("/fill", OS_WRITE);
    for (; left > kb; --left)
        REQUIRE(os_write(f, block, sizeof block));
    CHECK(os_close(f));
    s3_files_release();
}

static void cards(void)
{
    char v[16];
    /* Pulled out on the way, and at the end. */
    before_update(true);
    FAILED(install("level", pull_midway), LINK_STORE_CARD_ERROR);
    CHECK(!strcmp(in_flash("level"), "1.1.0"));
    model.disconnected = false;
    volume_release();
    still(true);
    /* Closed while the copy in flash is made: the card has it, whole. */
    before_update(true);
    untouched = changes;
    install("level", close_while_copying);
    CHECK_EQ(on_card("level", v), 1);
    CHECK(!strcmp(v, "1.2.0"));
    CHECK(!strcmp(in_flash("level"), "1.1.0"));
    all_closed();
    REQUIRE(look().state == LINK_STORE_READY);
    CHECK_EQ(state_of("level"), LINK_APP_INSTALLED);

    /* Full. */
    before_update(true);
    fill_card(10);
    link_store_t f = install("level", NULL);
    FAILED(f, LINK_STORE_NO_ROOM);
    CHECK_EQ(f.need_kb, (PACKAGE + 1023) / 1024);
    CHECK(f.most_kb > 5 && f.most_kb <= 10);
    CHECK(os_remove("/fill"));
    still(true);

    /* A file that is not the Store's stays what it is. */
    before_update(true);
    os_folder_t *folder = os_folder_open("/apps");
    os_entry_t e;
    char from[sizeof "/apps/" + sizeof e.name] = "";
    while (folder && os_folder_next(folder, &e))
        if (strstr(e.name, "level"))
            snprintf(from, sizeof from, "/apps/%s", e.name);
    os_folder_close(folder);
    CHECK(from[0] && os_rename(from, "/apps/mine.app"));
    REQUIRE(look().state == LINK_STORE_READY);
    CHECK(offer("level")->card_foreign && offer("level")->card);
    FAILED(install("level", NULL), LINK_STORE_STOPPED);
    FAILED(take("level"), LINK_STORE_STOPPED);
    CHECK_EQ(on_card("level", v), 1);
    CHECK(!strcmp(in_flash("level"), "1.1.0"));

    /* It becomes that after the page was made. */
    before_update(true);
    os_file_t *other = os_open(from, OS_WRITE);
    CHECK(other && os_write(other, bytes_of[1], 1024) && os_close(other));
    FAILED(install("level", NULL), LINK_STORE_CARD_FOREIGN);
    FAILED(take("level"), LINK_STORE_CARD_FOREIGN);
    /* Without its card an app may have an account there, so it stays. */
    before_update(true);
    model.disconnected = true;
    volume_release();
    has_files = true;
    FAILED(take("level"), LINK_STORE_CARD_ERROR);
    CHECK(!strcmp(in_flash("level"), "1.1.0"));
    has_files = false;
}

static void rooms(void)
{
    /* No free pages in flash. */
    nothing();
    device(false);
    uint8_t *a = simple("level", "1.1.0");
    publish();
    package("level", "1.1.0", a);
    REQUIRE(look().state == LINK_STORE_READY);
    unsigned kept = made;
    for (unsigned i = 0; i < PAGES - 1; ++i) {
        char id[16];
        snprintf(id, sizeof id, "full-%u", i);
        made = kept;
        memcpy(part + i * OS_APP_PAGE, make(id, "1.0.0", 1024, SUMIOS_API), 1024);
    }
    s3_apps_start(&board, 200);
    link_store_t f = install("level", NULL);
    FAILED(f, LINK_STORE_NO_ROOM);
    CHECK_EQ(f.need_kb, (PACKAGE + 1023) / 1024);
    CHECK_EQ(f.most_kb, 0);
    /* Flash that takes no more writes. */
    device(false);
    REQUIRE(look().state == LINK_STORE_READY);
    flash_full = true;
    FAILED(install("level", NULL), LINK_STORE_DAMAGED);
    CHECK(!in_flash("level")[0]);
    flash_full = false;
    CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);

    /* As many apps as the launcher takes. Another version of one still goes. */
    nothing();
    device(true);
    a = simple("level", "1.1.0");
    uint8_t *b = simple("s-007", "2.0.0");
    publish();
    package("level", "1.1.0", a);
    package("s-007", "2.0.0", b);
    kept = made;
    CHECK(os_make_folder("/apps"));
    for (unsigned i = 0; i < SHELL_APPS_MAX; ++i) {
        char id[16], path[64];
        snprintf(id, sizeof id, "s-%03u", i);
        made = kept;
        const os_package_t *p = (const void *)make(id, "1.0.0", 1024, SUMIOS_API);
        snprintf(path, sizeof path, "/apps/sumi-%s-%08x.app", id, (unsigned)p->crc);
        os_file_t *file = os_open(path, OS_WRITE);
        REQUIRE(file && os_write(file, p, 1024) && os_close(file));
    }
    REQUIRE(look().state == LINK_STORE_READY);
    CHECK_EQ(s3_apps_count(), SHELL_APPS_MAX);
    FAILED(install("level", NULL), LINK_STORE_LIBRARY_FULL);
    CHECK_EQ(state_of("s-007"), LINK_APP_UPDATE);
    CHECK_EQ(install("s-007", NULL).state, LINK_STORE_DONE);
    CHECK_EQ(take("s-007").state, LINK_STORE_DONE);
    CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);

    /* The package calls more than this system has. */
    nothing();
    device(false);
    a = make("level", "1.1.0", PACKAGE, SUMIOS_API);
    ((os_package_t *)(void *)a)->needs = 201;
    ((os_package_t *)(void *)a)->crc = catalog_crc(0, a + 16, PACKAGE - 16);
    on_list("level", "1.1.0", PACKAGE, a);
    in_index("level", "", says("1.1.0", SUMIOS_API, PACKAGE, a, "store/level/1.1.0.app"));
    publish();
    package("level", "1.1.0", a);
    REQUIRE(look().state == LINK_STORE_READY);
    FAILED(install("level", NULL), LINK_STORE_NEEDS_SYSTEM);
    CHECK_EQ(state_of("level"), LINK_APP_TOO_NEW);
    CHECK(!in_flash("level")[0]);

    /* The Portal installed it after the page was made. */
    nothing();
    device(false);
    a = simple("level", "1.1.0");
    publish();
    package("level", "1.1.0", a);
    REQUIRE(look().state == LINK_STORE_READY);
    CHECK_EQ(s3_apps_install(a, PACKAGE), S3_APPS_READY);
    unsigned before = shared->requests;
    CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);
    CHECK_EQ(shared->requests, before);
    CHECK_EQ(state_of("level"), LINK_APP_INSTALLED);
}

/* The power goes at every change of flash. After it the version before is
 * there or the new one, whole. */
static void power_cuts(bool card)
{
    before_update(card);
    static uint8_t flash_then[sizeof part];
    static files_disk_t card_then;
    memcpy(flash_then, part, sizeof part);
    card_then = files_disk;
    long from = changes;
    CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);
    long all = changes - from;
    CHECK(all > 80);
    unsigned old = 0, new = 0;
    for (long k = 0; k < all; k += 1) {
        REQUIRE(svc_store_close());
        volume_release();
        memcpy(part, flash_then, sizeof part);
        files_disk = card_then;
        s3_apps_start(&board, 200);
        REQUIRE(look().state == LINK_STORE_READY && state_of("level") == LINK_APP_UPDATE);
        power = k + 1;
        install("level", NULL);
        power = -1;
        volume_release();
        s3_apps_start(&board, 200); /* The next start. */
        const char *v = in_flash("level");
        char on[16] = "";
        if (card)
            CHECK_EQ(on_card("level", on), 1);
        if (!strcmp(v, "1.1.0"))
            ++old;
        else if (!strcmp(v, "1.2.0"))
            ++new;
        else if (!card || strcmp(on, "1.2.0")) /* The card's copy opens then. */
            CHECK(!"a version in flash after a power cut");
    }
    CHECK(old && new);
    printf("%ld power cuts: %u before, %u after\n", all, old, new);
}

/* The card stops at every one of its writes, and is as it was then after the
 * next start. */
static unsigned last_write;
static void stops(void) { model.disconnected |= model.writes >= last_write; }

static void card_cuts(void)
{
    before_update(true);
    static uint8_t flash_then[sizeof part];
    static files_disk_t card_then;
    memcpy(flash_then, part, sizeof part);
    card_then = files_disk;
    unsigned from = model.writes, old = 0, new = 0, both = 0;
    CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);
    unsigned all = model.writes - from;
    CHECK(all > 40);
    for (unsigned k = 1; k <= all; ++k) {
        REQUIRE(svc_store_close());
        volume_release();
        memcpy(part, flash_then, sizeof part);
        files_disk = card_then;
        s3_apps_start(&board, 200);
        REQUIRE(look().state == LINK_STORE_READY && state_of("level") == LINK_APP_UPDATE);
        last_write = model.fail_write = model.writes + k;
        install("level", stops);
        model.fail_write = 0;
        model.disconnected = false;
        volume_release();
        s3_apps_start(&board, 200);
        char v[16];
        unsigned n = on_card("level", v); /* Every one of them is whole. */
        CHECK(n == 1 || n == 2);
        both += n == 2;
        old += n == 1 && !strcmp(v, "1.1.0");
        new += n == 1 && !strcmp(v, "1.2.0");
    }
    CHECK(old && old + new + both == all);
    printf("%u card cuts: %u before, %u after, %u with both\n", all, old, new, both);
}

/* ---- The whole source at once ------------------------------------------------- */

static void put_in_flash(unsigned page, const uint8_t *data)
{
    memcpy(part + page * OS_APP_PAGE, data, ((const os_package_t *)(const void *)data)->size);
}

/* As many as the list has room for, each with a long summary. All of them come with one download. */
static void everything(void)
{
    enum { APPS = 60 };
    static const char lorem[] = "A summary of an ordinary length, as most of the apps have one";
    nothing();
    device(false);
    for (unsigned i = 0; i < APPS; ++i) {
        char id[16], more[200];
        snprintf(id, sizeof id, "app-%02u", i);
        uint8_t *data = make(id, "1.0.0", 1024, SUMIOS_API);
        char file[64];
        snprintf(file, sizeof file, "store/%s/1.0.0.app", id);
        on_list(id, "1.0.0", 1024, data);
        snprintf(more, sizeof more, "\"summary\":\"%s %u\",\"author\":\"Author %u\",", lorem, i, i);
        in_index(id, more, says("1.0.0", SUMIOS_API, 1024, data, file));
    }
    publish();
    unsigned before = shared->requests;
    link_store_t f = look();
    CHECK(f.state == LINK_STORE_READY && f.count == APPS);
    CHECK_EQ(shared->requests, before + 3); /* The list, its signature and the index. */
    for (unsigned i = 0; i < APPS; ++i) {
        char id[16], text[96];
        snprintf(id, sizeof id, "app-%02u", i);
        const link_app_t *a = offer(id);
        REQUIRE(a);
        snprintf(text, sizeof text, "%s %u", lorem, i);
        CHECK(!strcmp(a->summary, text) && a->icon && a->state == LINK_APP_NEW);
        snprintf(text, sizeof text, "Author %u", i);
        CHECK(!strcmp(a->author, text));
    }

    /* What is here of each, two of them with a newer version, one that needs a newer system and
     * one that the index leaves out. */
    nothing();
    for (unsigned i = 0; i < 20; ++i) {
        char id[16], file[64];
        snprintf(id, sizeof id, "app-%02u", i);
        if (i == 3) {
            on_list(id, "1.0.0", PACKAGE, make(id, "1.0.0", PACKAGE, SUMIOS_API));
        } else if (i != 17) {
            simple(id, i >= 18 ? "1.1.0" : "1.0.0");
        } else {
            uint8_t *newer = make(id, "1.1.0", PACKAGE, SUMIOS_API + 1);
            on_list(id, "1.1.0", PACKAGE, newer);
            snprintf(file, sizeof file, "store/%s/1.1.0.app", id);
            in_index(id, "", says("1.1.0", SUMIOS_API + 1, PACKAGE, newer, file));
        }
    }
    for (unsigned i = 0; i < 3; ++i) {
        static const char *const here[] = {"app-00", "app-18", "app-19"};
        put_in_flash(i, make(here[i], "1.0.0", 1024, SUMIOS_API));
    }
    s3_apps_start(&board, 200);
    publish();
    f = look();
    CHECK_EQ(f.count, 19);
    CHECK(!offer("app-03"));
    CHECK(state_of("app-00") == LINK_APP_INSTALLED && state_of("app-01") == LINK_APP_NEW);
    CHECK(state_of("app-17") == LINK_APP_TOO_NEW && offer("app-17")->incompatible);
    CHECK(state_of("app-18") == LINK_APP_UPDATE && state_of("app-19") == LINK_APP_UPDATE);
    /* One update after the other from the same list. */
    package("app-18", "1.1.0", bytes_of[18]);
    package("app-19", "1.1.0", bytes_of[19]);
    CHECK_EQ(install("app-18", NULL).state, LINK_STORE_DONE);
    CHECK(now_().token == f.token && state_of("app-19") == LINK_APP_UPDATE);
    CHECK_EQ(install("app-19", NULL).state, LINK_STORE_DONE);
    CHECK(now_().token == f.token && state_of("app-18") == LINK_APP_INSTALLED && state_of("app-19") == LINK_APP_INSTALLED);
    CHECK(!strcmp(in_flash("app-18"), "1.1.0") && !strcmp(in_flash("app-19"), "1.1.0"));
}

/* More text than there is room for: icons go first, and no app is missing. */
static void full_list(void)
{
    char id[16], more[200], long_text[LINK_APP_SUMMARY_MAX + 1];
    memset(long_text, 'x', LINK_APP_SUMMARY_MAX);
    long_text[LINK_APP_SUMMARY_MAX] = 0;
    nothing();
    device(false);
    static char row[512];
    unsigned apps = 0;
    /* The lines are as short as they can be, so that the most of them fit. */
    for (; apps < 94; ++apps) {
        snprintf(id, sizeof id, "%c%c", 'a' + apps / 26, 'a' + apps % 26);
        made = 0;
        uint8_t *data = make(id, "1.0", 1024, SUMIOS_API);
        char file[64];
        snprintf(file, sizeof file, "store/%s/1.0.app", id);
        on_list(id, "1.0", 1024, data);
        snprintf(more, sizeof more, "\"summary\":\"%s\",", long_text);
        snprintf(row, sizeof row, "%s", says("1.0", SUMIOS_API, 1024, data, file));
        /* Without the hosts, so that the index fits the buffer of this test. */
        char *hosts = strstr(row, ",\"network\"");
        strcpy(hosts, "}");
        in_index(id, more, row);
    }
    publish();
    REQUIRE(strlen(list_text) + 80 > OFFICIAL_MAX);
    link_store_t f = look();
    CHECK(f.state == LINK_STORE_READY && f.count == apps);
    unsigned texts = 0, icons = 0;
    for (unsigned i = 0; i < f.count; ++i) {
        CHECK(f.apps[i].name[0] && f.apps[i].summary && f.apps[i].author);
        texts += !strcmp(f.apps[i].summary, long_text);
        icons += f.apps[i].icon != NULL;
    }
    printf("a full list: %u apps, %u whole summaries, %u icons\n", apps, texts, icons);
    CHECK(texts > 60);
}

/* What the index says of the shelves, and what the system knows without it. */
static void shelves(void)
{
    nothing();
    device(false);
    uint8_t *a = make("alpha", "1.0.0", PACKAGE, SUMIOS_API), *b = make("beta", "1.0.0", PACKAGE, SUMIOS_API);
    on_list("alpha", "1.0.0", PACKAGE, a);
    on_list("beta", "1.0.0", PACKAGE, b);
    in_index("alpha", "\"category\":\"sound\",", says("1.0.0", SUMIOS_API, PACKAGE, a, "store/alpha/1.0.0.app"));
    in_index("beta", "\"category\":\"cooking\",", says("1.0.0", SUMIOS_API, PACKAGE, b, "store/beta/1.0.0.app"));
    simple("fishing", "1.0.0");
    simple("radio", "1.0.0");
    simple("sushi", "1.0.0");
    publish();
    REQUIRE(look().count == 5);
    /* The project's own have theirs from this build, and a category it does not know is no reason to
     * hide an app. */
    CHECK(offer("alpha")->category == LINK_SOUND && offer("beta")->category == LINK_TOOLS);
    CHECK(offer("fishing")->category == LINK_GAMES && offer("radio")->category == LINK_SOUND);
    CHECK(offer("fishing")->featured == 1 && offer("sushi")->fresh && !offer("alpha")->featured && !offer("alpha")->fresh);

    /* The lists of the index are the ones that count, before the apps or behind them. */
    for (unsigned behind = 0; behind < 2; ++behind) {
        publish();
        static const char lists[] = "\"featured\":[\"beta\",\"nobody\",\"alpha\",\"beta\"],"
                                    "\"new\":{\"version\":\"0.1.0\",\"apps\":[\"radio\"]}";
        snprintf(index_text, sizeof index_text, "{\"format\":1%s%s,\"apps\":[%s]%s%s}", behind ? "" : ",",
                 behind ? "" : lists, index_apps, behind ? "," : "", behind ? lists : "");
        serve_clear();
        serve(SOURCE "sumios.json", 200, index_text, strlen(index_text));
        serve(SOURCE "updates/sumios-apps.list", 200, list_text, strlen(list_text));
        serve(SOURCE "updates/sumios-apps.list.sig", 200, list_signature, sizeof list_signature);
        REQUIRE(look().count == 5);
        CHECK(offer("beta")->featured == 1 && offer("alpha")->featured == 2 && !offer("fishing")->featured);
        CHECK(offer("radio")->fresh && !offer("sushi")->fresh && !offer("beta")->fresh);
    }
}

/* A newer list comes in by another way while this one shows. The offer is not on it, so nothing
 * installs. */
static void replaced(void)
{
    nothing();
    device(false);
    uint8_t *a = simple("level", "1.1.0");
    publish();
    package("level", "1.1.0", a);
    REQUIRE(look().state == LINK_STORE_READY);
    nothing();
    make("level", "1.1.0", PACKAGE, SUMIOS_API);
    simple("level", "1.2.0");
    ++number;
    sign_list();
    CHECK_EQ(s3_official_offer((const uint8_t *)list_text, strlen(list_text), list_signature, sizeof list_signature), OFFICIAL_OK);
    unsigned before = shared->requests;
    FAILED(install("level", NULL), LINK_STORE_DAMAGED);
    CHECK_EQ(shared->requests, before);
    CHECK(!in_flash("level")[0]);
}

/* Flash has a build from outside that the owner allowed, newer than the
 * official version or the same. The Store offers the official one all the
 * same, and it takes that place, also when flash has no room for both. */
static void outside(bool card, bool same, bool full)
{
    char v[16];
    nothing();
    device(card);
    uint8_t *theirs = simple("level", "1.1.0");
    publish();
    package("level", "1.1.0", theirs);
    const char *version_of_mine = same ? "1.1.0" : "2.0.0";
    uint8_t *mine = make("level", version_of_mine, PACKAGE, SUMIOS_API);
    mine[PACKAGE - 1] ^= 1;
    ((os_package_t *)(void *)mine)->crc = catalog_crc(0, mine + 16, PACKAGE - 16);
    put_in_flash(0, mine);
    for (unsigned i = 1; full && i < PAGES - 1; ++i) {
        char id[16];
        snprintf(id, sizeof id, "fill-%02u", i);
        put_in_flash(i, make(id, "1.0.0", 1024, SUMIOS_API));
    }
    s3_apps_start(&board, 200);

    /* Not allowed, so it is only an app of that version. */
    CHECK_EQ(look().state, LINK_STORE_READY);
    CHECK_EQ(state_of("level"), LINK_APP_INSTALLED);
    permitted = mine;
    CHECK_EQ(look().state, LINK_STORE_READY);
    const link_app_t *a = offer("level");
    CHECK(a && a->state == LINK_APP_UPDATE && !strcmp(a->have, version_of_mine) && !strcmp(a->version, "1.1.0"));
    if (full && !card) {
        FAILED(install("level", NULL), LINK_STORE_NO_ROOM);
        CHECK(!strcmp(in_flash("level"), version_of_mine));
    } else {
        CHECK_EQ(install("level", NULL).state, LINK_STORE_DONE);
        CHECK(s3_install_flash("level") && !memcmp(s3_install_flash("level"), theirs, PACKAGE));
        CHECK_EQ(on_card("level", v), card);
        CHECK_EQ(look().state, LINK_STORE_READY);
        CHECK(state_of("level") == LINK_APP_INSTALLED && !strcmp(offer("level")->have, "1.1.0"));
    }

    /* A file on the card that is not the Store's is in the way as ever. */
    if (card) {
        os_file_t *file = os_open("/apps/mine.app", OS_WRITE);
        REQUIRE(file && os_write(file, mine, PACKAGE) && os_close(file));
        os_entry_t e;
        os_folder_t *f = os_folder_open("/apps");
        char own[sizeof "/apps/" + sizeof e.name] = "";
        while (f && os_folder_next(f, &e))
            if (!strncmp(e.name, "sumi-level-", 11))
                snprintf(own, sizeof own, "/apps/%s", e.name);
        os_folder_close(f);
        REQUIRE(own[0] && os_remove(own));
        s3_files_release();
        put_in_flash(0, mine);
        CHECK_EQ(look().state, LINK_STORE_READY);
        CHECK(offer("level")->card_foreign);
        FAILED(install("level", NULL), LINK_STORE_STOPPED);
    }
    permitted = NULL;
}

#ifdef S3_STORE_DEV
/* Real signed files served over local TLS. No firmware package table. */
#define REF_PATH "/repos/Arkazzae/SumiOS/git/ref/heads/dev"
#define DEV_SHA "0123456789abcdef0123456789abcdef01234567"
static const char *dev_revision;
static resource_t *serve_dev(const char *file)
{
    static uint8_t data[4 * OS_APP_PAGE];
    char path[256];
    const char *root = getenv("DEV_STORE_ROOT");
    snprintf(path, sizeof path, "%s/%s", root ? root : ".", file);
    FILE *f = fopen(path, "rb");
    REQUIRE(f);
    size_t n = fread(data, 1, sizeof data, f);
    REQUIRE(n && !ferror(f) && fgetc(f) == EOF);
    fclose(f);
    snprintf(path, sizeof path, "/Arkazzae/SumiOS/%s/%s", dev_revision, file);
    return serve(path, 200, data, n);
}

static void from_dev(bool card)
{
    static const char *const names[] = {"pedometer", "video", "map", "wikipedia", "flashcards"};
    device(card);
    serve_clear();
    static const char ref[] = "{\"ref\":\"refs/heads/dev\",\"object\":{\"sha\":\"" DEV_SHA "\",\"type\":\"commit\"}}";
    resource_t *tip = serve(REF_PATH, 200, ref, sizeof ref - 1);
    dev_revision = DEV_SHA;
    resource_t *index = serve_dev("sumios.json");
    serve_dev(SVC_STORE_LIST);
    resource_t *signature = serve_dev(SVC_STORE_LIST ".sig");
    shared->bodies[signature->at + 2] ^= 1;
    CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
    shared->bodies[signature->at + 2] ^= 1;
    link_store_t list = look();
    REQUIRE(list.state == LINK_STORE_READY);
    CHECK_EQ(shared->refs, 2);
    if (card) {
        /* Reopen after losing all session RAM. Still recheck the branch and
         * signed list, but never request the same pinned index. */
        REQUIRE(svc_store_close());
        memset(room, 0xa5, SVC_STORE_ROOM);
        unsigned before = shared->requests;
        index->status = 404;
        REQUIRE(look().count == list.count);
        CHECK_EQ(shared->requests, before + 3);
        /* A byte more at its end, and the file counts for nothing. */
        os_file_t *cache = os_open("/SumiOS/store-dev.idx", OS_APPEND);
        REQUIRE(cache && os_write(cache, " ", 1) && os_close(cache));
        s3_files_release();
        CHECK_EQ(look().state, LINK_STORE_UNREACHABLE);
        index->status = 200;
        REQUIRE(look().count == list.count);
        /* Same packages, new revision: do not keep old descriptions. */
        dev_revision = "1123456789abcdef0123456789abcdef01234567";
        shared->bodies[tip->at + (size_t)(strstr(ref, DEV_SHA) - ref)] = '1';
        serve_dev("sumios.json");
        serve_dev(SVC_STORE_LIST);
        serve_dev(SVC_STORE_LIST ".sig");
        before = shared->requests;
        list = look();
        REQUIRE(list.state == LINK_STORE_READY);
        CHECK_EQ(shared->requests, before + 4);
    }
    /* A new branch tip or an API outage cannot change the rest of the session. */
    tip->status = 403;
    if (!card) {
        /* Only a refresh changes the source. Both errors discard the last SHA. */
        serve_clear();
        dev_revision = "dev";
        serve_dev("sumios.json");
        serve_dev(SVC_STORE_LIST);
        serve_dev(SVC_STORE_LIST ".sig");
        tip = serve(REF_PATH, 403, ref, sizeof ref - 1);
        list = look();
        REQUIRE(list.state == LINK_STORE_READY);
        tip->status = 200;
        shared->bodies[tip->at + (size_t)(strstr(ref, DEV_SHA) - ref)] = '/';
        list = look();
        REQUIRE(list.state == LINK_STORE_READY);
        CHECK_EQ(shared->refs, 2);
    }
    REQUIRE(list.count >= sizeof names / sizeof *names);
    REQUIRE(s3_official_sequence() > 0);
    for (unsigned i = 0; i < sizeof names / sizeof *names; ++i) {
        const char *id = names[i];
        official_entry_t newest;
        REQUIRE(s3_apps_newest(id, &newest)); /* The Portal's offer. */
        const link_app_t *app = offer(id);
        REQUIRE(app && app->state == LINK_APP_NEW && app->card == card);
        CHECK(!strcmp(app->version, newest.version));
        CHECK_EQ(app->size, newest.size);
        char path[64];
        snprintf(path, sizeof path, "store/%s/%s.app", id, newest.version);
        resource_t *file = serve_dev(path);
        if (!i) {
            shared->bodies[file->at + file->size - 1] ^= 1;
            FAILED(install(id, NULL), LINK_STORE_DAMAGED);
            CHECK(s3_apps_find(id) < 0);
            shared->bodies[file->at + file->size - 1] ^= 1;
        }
        CHECK_EQ(install(id, NULL).state, LINK_STORE_DONE);
        CHECK_EQ(opens(id), S3_APPS_READY);
        CHECK_EQ(offer(id)->card, card);
        CHECK_EQ(state_of(id), LINK_APP_INSTALLED);
        library_cover_file_t copy;
        CHECK_EQ(s3_apps_file(s3_apps_find(id), &copy), card);
        s3_official_forget();
        REQUIRE(s3_official_sequence() > 0);
        CHECK_EQ(opens(id), S3_APPS_READY);
        printf("dev Store: %s %s on %s\n", id, newest.version, card ? "SD" : "flash");
    }
    CHECK_EQ(shared->refs, card ? 6 : 2);
    REQUIRE(svc_store_close());
}
#endif

int main(void)
{
    begin_server();
    list_lines = calloc(110, sizeof *list_lines);
    REQUIRE(list_lines);
    memset(area, 0xff, sizeof area);
#ifdef S3_STORE_DEV
    from_dev(false);
    from_dev(true);
    end_server();
    free(room);
    free(list_lines);
    TEST_END();
#endif
    offers();
    disagreement();
    authors();
    lists();
    from_one_to_the_next(false);
    from_one_to_the_next(true);
    for (int i = 0; i < 4; ++i)
        superseded(i & 1, i & 2);
    failures(false);
    failures(true);
    cards();
    rooms();
    everything();
    full_list();
    shelves();
    replaced();
    for (int i = 0; i < 8; ++i)
        outside(i & 1, i & 2, i & 4);
    power_cuts(false);
    power_cuts(true);
    card_cuts();
    REQUIRE(svc_store_close());
    CHECK(!svc_store_open() && now_().state == LINK_STORE_CLOSED);
    printf("connections made %u, wakes %u\n", svc_posix_connections(), wakes);

    end_server();
    free(room);
    free(list_lines);
    if (!test_failures)
        puts("the store over the network passes");
    TEST_END();
}
