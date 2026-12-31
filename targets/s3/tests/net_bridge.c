/* A private USB bus over stdin/stdout. The test speaks Ethernet, the
 * firmware still transfers each packet through the controller FIFOs.
 *
 *   net_bridge [language] [image]...
 *
 * An image is what the apps partition holds, and it can be written. The
 * packages in all of them are official, but for those with the name Foreign.
 * The test counts the size of a frame, and a size under 14 or from 2000 on is
 * one of the commands in main. After command 2023 the same frames travel over
 * Wi-Fi: its link and the stack of the services, without the cable. */
#include "../net/portal.c" /* For its memory. */
#include "../civil.h"
#include "../home.h"
#include "../lock.h"
#include "../mirror.h"
#include "../notify.h"
#include "../preferences.h"
#include "../shot.h"
#include "../show.h"
#include "../store.h"
#include "../vault.h"
#include "../boot/loader/sha256.h"
#include "../card/apps.h"
#include "../card/volume.h"
#include "../fiber.h"
#include "../flash.h"
#include "../svc/room.h"
#include "../svc/transport.h"
#include "../wifi/manager.h"
#include "../../../components/system/src/album_jpeg.h"
#include "../../../components/system/src/direct/direct.h"
#include "../../../components/system/src/fat.h"
#include "../../../components/shell/src/find.h"
#include "portal/settings.h"
#include "usb_model.h"
#include "files_disk.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static uint32_t now = UINT32_MAX - 1100;
static uint8_t input[NCM_NTB], output[NCM_NTB];
static unsigned used;
static bool broken, redrawn;

/* The app that is open beside the Portal, see main, and the player. */
static bool app;
static bool refused, stopped;
static os_error_t heard; /* The last error of the app, see miss. */
const char *s3_app_id(void) { return app ? "app" : ""; }
const char *s3_app_waiting(void) { return NULL; }
void s3_play_refuse(bool refuse) { refused = refuse; }
void s3_play_stop(void) { stopped = true; }
void s3_notify_gone(const char *id) { (void)id; }
/* The card's dates follow the simulated time, and command 2012 moves them on. */
static unsigned later;
bool os_time(os_time_t *time)
{
    unsigned s = (now + 1100) / 1000 + later;
    *time = (os_time_t){.year = 2023, .month = 11, .day = 14, .hour = s / 3600 % 24,
                        .minute = s / 60 % 60, .second = s % 60};
    return true;
}
/* A clock set by hand that nothing may correct, until command 2009 takes it
 * away. civil.c's rules have a test of their own. */
static int64_t wall = INT64_C(1700000000000000);
static bool follows; /* Or one that anybody may, from command 2024 on. */
int64_t s3_wall_utc(void) { return wall; }
static bool behind_pin; /* The device is locked. */
bool s3_locked(void) { return behind_pin; }
bool s3_wall_offer(int64_t utc_us, int64_t earliest)
{
    if ((wall != INT64_MIN && !follows) || utc_us < earliest * 1000000)
        return false;
    wall = utc_us;
    return true;
}
int os_zone_offset(int64_t utc) { return os_city_offset(s3_preferences()->city, utc); }
const char *os_language(void) { return s3_preferences()->language; }

/* The screen, for the real mirror.c: a slope, columns that no run makes
 * shorter, and a square that the arrows move. Another key gives the slope its
 * colour. From command 2030 on every turn has another picture. */
static struct {
    desktop_t desktop;
    unsigned x, y, colour, time;
    bool secret, dark, moves, shooting, down[0x10000]; /* Keys that are, by code. */
    uint16_t held[S3_PORTAL_HELD];
} glass = {.x = 112, .y = 60};
static _Alignas(16) uint8_t strips[2 * 4352];
void *s3_show_lend(size_t *size) { *size = sizeof strips; return strips; }
bool s3_shot_busy(void) { return glass.shooting; }
unsigned s3_strip_piece(void) { return 8; }
bool s3_private(const desktop_t *d) { assert(d == &glass.desktop); return glass.secret; }
void s3_strip(const desktop_t *d, unsigned x, unsigned columns, uint16_t *out)
{
    assert(!glass.secret && !glass.shooting && !glass.dark && d == &glass.desktop);
    assert(columns == 8 && x % 8 == 0 && x + columns <= GFX_W && (uint8_t *)out == strips);
    for (unsigned i = 0; i < columns; ++i)
        for (unsigned y = 0; y < GFX_ROWS; ++y) {
            unsigned at = x + i;
            bool square = at - glass.x < 16 && y - glass.y < 16;
            *out++ = y >= GFX_H ? 0xdead : square ? 0xffff :
                     at / 16 == 4 ? (uint16_t)((at * 211 + y) * 40503u) :
                     at / 16 == 12 ? (uint16_t)glass.time : (uint16_t)(y / 9 * 2 + glass.colour * 64);
        }
}

/* What the runtime does with a picture and with the keys. */
static void screen_turn(void)
{
    os_key_t key;
    bool draws = glass.moves;
    while (s3_portal_key(glass.held, &key)) {
        if (key.kind == OS_RELEASE)
            glass.down[key.code] = false;
        if (glass.secret || key.kind == OS_RELEASE)
            continue;
        glass.down[key.code] = true;
        draws = true;
        if (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT)
            glass.x += key.code == OS_KEY_LEFT ? -8u : 8u;
        else if (key.code == OS_KEY_UP || key.code == OS_KEY_DOWN)
            glass.y += key.code == OS_KEY_UP ? -8u : 8u;
        else
            glass.colour = key.code + key.held;
    }
    if (!draws || glass.dark)
        return;
    ++glass.time;
    s3_mirror_shown(&glass.desktop);
}

/* The settings, and a flash that takes no more writes after command 9. */
static bool store_full;

/* What home.c keeps, or the small launcher runs without it. The desktop's
 * tour has the real one. */
static shell_settings_t shell = {.clock_24 = true};
static bool small;
const shell_settings_t *s3_home_settings(void) { return small ? NULL : &shell; }
bool s3_home_change(const shell_settings_t *next)
{
    assert(!small);
    if (next->face == SHELL_WEATHER || store_full)
        return false;
    shell = *next;
    return true;
}

/* The network of the services, as svc/net.c and wifi/manager.c have it. */
static ip_stack_t services;
static ip_link_t station;
static bool on_air; /* The Portal runs over Wi-Fi, or did. */
static unsigned arrived_size;

static void write16(unsigned value)
{
    putchar(value & 255);
    putchar(value >> 8);
}

ip_stack_t *svc_net_stack(void) { return &services; }
ip_link_t *svc_net_link(void) { return station.up ? &station : NULL; }

#ifdef S3_WIFI_SHOWN
static const uint8_t *arrived;
static uint8_t leaving[IP_FRAME];
static uint8_t *air_buffer(void *context) { (void)context; return leaving; }
static bool air_submit(void *context, unsigned size)
{
    static uint8_t pad[60];
    (void)context;
    assert(size <= sizeof leaving);
    write16(size < sizeof pad ? sizeof pad : size);
    fwrite(leaving, 1, size, stdout);
    if (size < sizeof pad)
        fwrite(pad, 1, sizeof pad - size, stdout);
    return true;
}
static unsigned air_receive(void *context, const uint8_t **frame)
{
    (void)context;
    unsigned size = arrived_size;
    *frame = arrived;
    arrived_size = 0;
    return size;
}
static const ip_link_ops_t air_ops = {air_buffer, air_submit, air_receive};

static bool network, allowed = true, unreachable;
static uint8_t security = S3_WIFI_WPA2;
static unsigned holds;
void s3_wifi_hold(void) { ++holds; }
void s3_wifi_release(void) { assert(holds--); }
bool s3_wifi_allowed(void) { return allowed; }
uint8_t s3_wifi_state(void) { return unreachable ? LINK_FAILED : network ? LINK_ONLINE : LINK_SEARCHING; }
uint8_t s3_wifi_reason(void) { return unreachable ? LINK_OUT_OF_REACH : 0; }
uint8_t s3_wifi_bars(void) { return network ? 2 : 0; }
bool s3_wifi_joined(s3_wifi_net_t *out)
{
    *out = (s3_wifi_net_t){.name = {.len = 6, .bytes = "Home \""}, .security = security, .rssi = -70};
    return network;
}

/* 192.168.1.23/24, a router, and three hosts whose addresses it has. */
#define AIR_ADDRESS 0xc0a80117u
#define AIR_ROUTER  0xc0a80101u
static void join(uint32_t address)
{
    static const uint8_t hosts[] = {1, 50, 51, 52}, mac[6] = {2, 0, 0, 0, 0, 9}, seed[32] = {7};
    if (!services.links[0]) {
        ip_init(&services, seed, now);
        station = (ip_link_t){.ops = &air_ops, .up = true};
        memcpy(station.mac, mac, 6);
        assert(ip_attach(&services, &station));
    }
    station.up = network = true;
    ip_configure(&services, &station, address, 0xffffff00, AIR_ROUTER);
    for (unsigned i = 0; i < sizeof hosts; ++i)
        ip_arp_add(&services, &station, (AIR_ROUTER & ~255u) | hosts[i], (uint8_t[]){2, 0, 0, 0, 0, hosts[i]});
}

static void lose(void)
{
    ip_detach(&services, &station);
    station.up = network = false;
}
#endif

static uint8_t kept[16];
static uint8_t taken[256]; /* The apps that may not connect, see svc/access.h. */
static size_t taken_size;
enum s3_storage s3_storage(void) { return S3_FLASH; }
bool s3_app_save(const char *id, const char *name, const void *data, size_t size)
{
    assert(!strcmp(id, S3_SYSTEM_ID));
    if (!strcmp(name, S3_TAKEN_KEY)) {
        assert(size <= sizeof taken);
        if (!store_full) {
            taken_size = size;
            memcpy(taken, data, size);
        }
        return !store_full;
    }
    assert(size <= sizeof kept);
    if (!store_full)
        memcpy(kept, data, size);
    return !store_full;
}
size_t s3_app_load(const char *id, const char *name, void *data, size_t size)
{
    if (strcmp(id, S3_SYSTEM_ID) || strcmp(name, S3_TAKEN_KEY))
        return 0;
    memcpy(data, taken, taken_size < size ? taken_size : size);
    return taken_size;
}

#ifdef S3_WIFI_SHOWN
/* The networks as manager.c keeps them, which has tests of its own. net_bridge_dev
 * is a build without Wi-Fi. */
static struct { link_name_t name; char password[LINK_PASSWORD_MAX + 1]; } joined[LINK_KNOWN_MAX];
static unsigned joined_count;

static unsigned joined_at(const link_name_t *name)
{
    unsigned i = 0;
    while (i < joined_count && (joined[i].name.len != name->len || memcmp(joined[i].name.bytes, name->bytes, name->len)))
        ++i;
    return i;
}

bool s3_wifi_known(unsigned i, link_name_t *name, bool *locked)
{
    if (i >= joined_count)
        return false;
    *name = joined[i].name;
    *locked = joined[i].password[0];
    return true;
}

s3_wifi_kept_t s3_wifi_remember(const link_name_t *name, const char *password)
{
    size_t n = strlen(password);
    unsigned i = joined_at(name);
    if (!name->len || name->len > LINK_NAME_MAX || (n && n < 8) || n > LINK_PASSWORD_MAX)
        return S3_WIFI_BAD;
    if (i == LINK_KNOWN_MAX)
        return S3_WIFI_FULL;
    if (store_full)
        return S3_WIFI_UNSAVED;
    joined_count += i == joined_count;
    joined[i].name = *name;
    strcpy(joined[i].password, password);
    return S3_WIFI_KEPT;
}

s3_wifi_kept_t s3_wifi_forget(const link_name_t *name)
{
    unsigned i = joined_at(name);
    if (i == joined_count)
        return S3_WIFI_BAD;
    if (store_full)
        return S3_WIFI_UNSAVED;
    memmove(&joined[i], &joined[i + 1], (--joined_count - i) * sizeof joined[0]);
    return S3_WIFI_KEPT;
}
#endif

/* Nobody searches for a city here. */
bool find_starts(const char *text, const char *typed) { (void)text; (void)typed; abort(); }

/* The services themselves are not here, only the forms for them. */
int api_request(direct_t *d) { (void)d; abort(); }
int feed_request(direct_t *d, int max) { (void)d; (void)max; abort(); }
int ftp_request(direct_t *d) { (void)d; abort(); }
int mail_request(direct_t *d) { (void)d; abort(); }
int music_command(const char *a, const os_track_t *t, int n, int f, direct_t *d)
{
    (void)a; (void)t; (void)n; (void)f; (void)d;
    abort();
}
int network_ready(void) { abort(); }
void svc_conn_close(svc_conn_t *c) { (void)c; }
void svc_tcp_close(int handle) { (void)handle; }
void svc_sockets_forget(const void *at, size_t size) { (void)at, (void)size; }
void tls_clear(tls_client_t *t) { (void)t; }
bool interrupted(void) { return false; }
bool album_jpeg(const uint8_t *in, size_t size, uint16_t *out) { (void)in; (void)size; (void)out; abort(); }

/* The apps partition: images of whole pages, one at a time. The launcher
 * keeps what it has read of the card in the last page. */
enum { IMAGES = 3, IMAGE = 8 * OS_APP_PAGE };
static _Alignas(16) uint8_t images[IMAGES][IMAGE];
static official_entry_t listed[32];
static unsigned image_count, listed_count, shown;

#ifdef S3_STORE_DEV
/* Separate from the partition the browser installs to. */
static uint8_t lists[2 * OFFICIAL_COPY];
static uint8_t *area(uint32_t at, unsigned n)
{
    assert(at >= OFFICIAL_AREA && at + n <= OFFICIAL_AREA + sizeof lists);
    return lists + (at - OFFICIAL_AREA);
}
static bool list_read(uint32_t at, void *out, unsigned n) { memcpy(out, area(at, n), n); return true; }
static bool list_program(uint32_t at, const void *bytes, unsigned n)
{
    uint8_t *p = area(at, n);
    for (unsigned i = 0; i < n; ++i)
        p[i] &= ((const uint8_t *)bytes)[i];
    return true;
}
static bool list_erase(uint32_t at) { memset(area(at, S3_SECTOR), 0xff, S3_SECTOR); return true; }
const official_io_t s3_official_io = {list_read, list_program, list_erase};
enum { SDK_SLOTS = 200 };
#else
enum { SDK_SLOTS = 1 };
#endif

static bool flash_read(uint32_t at, void *out, unsigned n)
{
    assert(at % 4 == 0 && n <= S3_PAGE && at + n <= IMAGE);
    memcpy(out, images[shown] + at, n);
    return true;
}

static bool flash_program(uint32_t at, const void *bytes, unsigned n)
{
    assert(at % 4 == 0 && n % 4 == 0 && at / S3_PAGE == (at + n - 1) / S3_PAGE && at + n <= IMAGE);
    for (unsigned i = 0; i < n && !store_full; ++i)
        images[shown][at + i] &= ((const uint8_t *)bytes)[i];
    return true;
}

static bool flash_erase(uint32_t at)
{
    assert(at % CATALOG_SECTOR == 0 && at < IMAGE);
    if (!store_full)
        memset(images[shown] + at, 0xff, CATALOG_SECTOR);
    return true;
}

static s3_apps_board_t library = {
    .flash = {.pages = 8, .read = flash_read, .program = flash_program, .erase = flash_erase},
};

static bool is_listed(const uint8_t *sha, uint32_t size, char *id)
{
    for (unsigned i = 0; i < listed_count; ++i)
        if (listed[i].size == size && !memcmp(listed[i].sha256, sha, 32)) {
            strcpy(id, listed[i].id);
            return true;
        }
    return false;
}

static bool is_named(const char *id, uint32_t size)
{
    for (unsigned i = 0; i < listed_count; ++i)
        if (listed[i].size == size && !strcmp(listed[i].id, id))
            return true;
    return false;
}

/* The signed list, which has the versions as well. An older one is without
 * the last package. */
static bool older;
static bool each(void (*entry)(void *context, const official_entry_t *entry), void *context)
{
    for (unsigned i = 0; i + older < listed_count; ++i)
        entry(context, &listed[i]);
    return true;
}

/* As if the owner had allowed every package from outside. */
static bool all_allowed(const uint8_t *sha256)
{
    (void)sha256;
    return true;
}

static void show_image(unsigned i)
{
    shown = i;
    library.flash.view = images[i];
    library.listed = is_listed;
    library.named = is_named;
#ifdef S3_STORE_DEV
    library.listed = s3_official;
    library.named = s3_official_named;
    library.each = s3_official_each;
#endif
    s3_apps_start(&library, SDK_SLOTS);
}

/* The launcher has the board's memory only while the Portal has not. */
static _Alignas(16) uint8_t launcher[S3_APPS_STATE];
static void *launcher_memory(void) { return launcher; }
static void look(void)
{
    static _Alignas(16) uint8_t borrowed[S3_APPS_WORK];
    library.memory = launcher_memory;
    s3_apps_start(&library, SDK_SLOTS);
    s3_apps_look(borrowed, false);
    library.memory = NULL;
    memset(launcher, 0xa5, sizeof launcher);
    s3_apps_start(&library, SDK_SLOTS);
}

static void load_image(const char *path)
{
    assert(image_count < IMAGES);
    uint8_t *at = images[image_count];
    memset(at, 0xff, IMAGE);
    FILE *f = fopen(path, "rb");
    assert(f && fread(at, 1, IMAGE, f));
    fclose(f);
    show_image(image_count++);
    const os_package_t *p;
    for (unsigned at_page = 0; (p = s3_apps_next(&at_page));) {
        if (!strcmp(p->name, "Foreign"))
            continue;
        assert(listed_count < sizeof listed / sizeof *listed);
        s3_sha256_t hash;
        s3_sha256_begin(&hash);
        s3_sha256_add(&hash, (const uint8_t *)p, p->size);
        official_entry_t *e = &listed[listed_count++];
        *e = (official_entry_t){.kind = OFFICIAL_APP, .size = p->size};
        s3_sha256_end(&hash, e->sha256);
        memcpy(e->id, p->id, sizeof p->id);
        memcpy(e->version, p->version, sizeof p->version);
    }
}

bool vault_random(uint8_t *out, size_t size)
{
    static unsigned pos;
    if (broken)
        return false;
    while (size--)
        *out++ = pos++;
    return true;
}

/* How far the requests are. */
static unsigned states(void)
{
    unsigned all = 0;
    for (unsigned i = 0; i < CLIENTS; ++i)
        all = all * 7 + memory.clients[i].http.state;
    return all;
}

/* The scheduler runs every other task between two steps, here for a tenth of
 * a millisecond. After a pause the next one has begun. A step that only
 * moves bytes of files has a bound in sectors, however many connections
 * there are. This card has the smallest clusters, so a new one for each
 * sector that is written. Only the first write after a card was pulled out
 * looks past the clusters that were written before that, and the first read
 * looks for the volume. */
static void pump(void)
{
    enum { PASSES = 10, MOST_MS = 5, MOST_READ = 9, MOST_WRITTEN = 25, MOUNT = 9 };
    static unsigned passes, hurried;
    static uint32_t written, mounted;
    uint32_t wait = s3_portal_wait();
    if (wait) {
        now += wait;
        passes = hurried = 0;
    } else if (++passes == PASSES) {
        ++now;
        passes = 0;
        assert(++hurried < MOST_MS);
    }
    if (on_air)
        ip_poll(&services, now); /* The services' own turn. */
    unsigned before = states(), reads = model.reads, writes = model.writes;
    redrawn |= s3_portal_step(now, 67, app);
    screen_turn();
    assert(!app || os_error() == heard);
    reads = model.reads - reads;
    writes = model.writes - writes;
    if (before == states() && !(memory.holder && (memory.holder->state == HTTP_LIST || memory.holder->state == HTTP_SHOP)))
        assert(reads + writes <= (writes ? MOST_WRITTEN : MOST_READ) + (mounted == volume_generation ? 0u : MOUNT) ||
               (writes && written != volume_generation));
    mounted = volume_generation;
    if (writes)
        written = volume_generation;
    uint8_t packet[64];
    usb_model_take(1, packet);
    int size = usb_model_take(2, packet);
    if (size >= 0) {
        assert(used + size <= sizeof output);
        memcpy(output + used, packet, size);
        used += size;
        if (size < 64) {
            assert(used >= 44 && !memcmp(output, "NCMH", 4) &&
                   !memcmp(output + 12, "NCM0", 4) && output[20] == 30);
            assert(output[22] + 256u * output[23] == used - 30);
            write16(used - 30);
            assert(fwrite(output + 30, 1, used - 30, stdout) == used - 30);
            used = 0;
        }
    }
    assert(usb_model_valid());
}

static bool shopping(void)
{
    return memory.holder && memory.holder->state == HTTP_SHOP;
}

/* Until nothing is on the cable and no listing is at work. */
static bool busy(void)
{
    for (unsigned i = 0; i < CLIENTS; ++i)
        if (memory.clients[i].http.state == HTTP_LIST || memory.clients[i].http.state == HTTP_SEEK)
            return true;
    if (on_air)
        return arrived_size || (memory.wifi && now - memory.active < LINGER);
    return memory.usb.queued || memory.usb.count || now - memory.active < LINGER;
}

static void drain(void)
{
    enum { SHOP_STEPS = 6 }; /* So that the peer can break in. */
    unsigned steps = 0;
    do {
        pump();
        assert(++steps < 4000);
    } while (busy() && (steps < SHOP_STEPS || used || !shopping()));
    assert(!used);
    /* A password may have been there. Nothing stays for the next request. */
    for (unsigned i = 0; !memory.holder && i < ROOM; ++i)
        assert(!memory.room[i]);
}

static void finish(void)
{
    write16(0);
    fwrite(s3_portal()->code, 1, 6, stdout);
    putchar(s3_portal()->state | s3_portal()->ended << 7 | s3_portal()->why << 3);
    putchar(s3_portal()->paired);
    write16(now);
    putchar(redrawn);
    redrawn = false;
    fflush(stdout);
}

static void control(unsigned type, unsigned code, unsigned value, unsigned index)
{
    uint8_t data[64];
    usb_model_setup(type, code, value, index, 0);
    pump();
    assert(usb_model_take(0, data) == 0);
    pump();
}

/* An app beside the Portal, with every file open that it may have. The error
 * of its last call is its own, whatever the Portal does. */
static os_file_t *own[FILES_OPEN - 1];
static os_folder_t *listing;

static void miss(void)
{
    os_entry_t e;
    assert(!os_look("/none", &e));
    heard = os_error();
}

static void app_open(void)
{
    static const char *const names[] = {"/app0.txt", "/app1.txt", "/app2.txt"};
    assert(!app);
    s3_portal_yield(); /* As s3_app_open does. */
    app = true;
    for (unsigned i = 0; i < FILES_OPEN - 1; ++i)
        assert((own[i] = os_open(names[i], i == 1 ? OS_APPEND : OS_WRITE)));
    assert((listing = os_folder_open("/")));
    assert(!os_open("/info.txt", OS_READ) && os_error() == OS_FULL);
    miss();
}

/* Neither side gets anywhere with a handle of the other. */
static void app_use(void)
{
    os_file_t *theirs = memory.send.file;
    for (unsigned i = 0; i < CLIENTS && !theirs; ++i)
        theirs = memory.clients[i].http.file;
    char byte = 0;
    if (theirs)
        assert(!os_write(theirs, "x", 1) && !os_read(theirs, &byte, 1) && !os_close(theirs) && !byte);
    os_error_t before = s3_files_guest(true, OS_OK);
    assert(!os_write(own[0], "x", 1) && !os_close(own[1]) && os_error() == OS_FAILED);
    s3_files_guest(false, before);
    os_entry_t e;
    for (unsigned i = 0; i < FILES_OPEN - 1; ++i)
        assert(os_write(own[i], "beside ", 7));
    if (!os_folder_next(listing, &e))
        assert(os_error() == OS_OK);
    miss();
}

/* What s3_app_close does. The app forgot two of its files. */
static void app_close(void)
{
    assert(app && os_close(own[0]));
    s3_files_release();
    app = false;
}

static void open_link(void)
{
    usb_model_init();
    s3_portal_open();
    assert(s3_portal()->state == USB_START && s3_portal_on() && refused && stopped);
    for (int i = 0; i < 28; i++)
        pump();
    assert(usb_model_connected());
    usb_model_event(3u << 12);
    pump();
    control(0, 5, 6, 0);
    control(0, 9, 1, 0);
    /* Linux cdc_ncm probes the data interface by selecting alternate 1,
     * resetting it to alternate 0, then selecting alternate 1 again after
     * GET_NTB_PARAMETERS. The Portal must survive that toggle. */
    control(1, 11, 1, 1);
    pump();
    assert(s3_portal()->state == USB_LISTEN);
    control(1, 11, 0, 1);
    pump();
    assert(s3_portal()->state == USB_LISTEN);
    control(1, 11, 1, 1);
    drain();
    assert(s3_portal()->state == USB_LISTEN);
}

static void stop(void)
{
    s3_portal_close();
    for (unsigned i = 0; i < 30; ++i)
        pump();
    assert(!s3_portal_pending() && !s3_portal_runs() && usb_model_restored() && !s3_portal_on() && !refused);
    for (size_t i = 0; i < sizeof memory; ++i)
        assert(!((uint8_t *)&memory)[i]);
}

#ifdef S3_WIFI_SHOWN
/* The cable is out. */
static void unplug(void)
{
    stop();
    usb_model_init();
    on_air = true;
}

/* On the cable's port never, and only one. */
static void open_air(void)
{
    stopped = false;
    assert(on_air && !s3_portal_on() && !holds);
    s3_portal_open_wifi(false);
    assert(s3_portal()->ended && !s3_portal_on() && !holds);
    s3_portal_open_wifi(true);
    if (!allowed || app)
        return;
    assert(s3_portal()->state == USB_START && s3_portal()->wifi && holds == 1 && refused && stopped);
    s3_portal_open(); /* The cable has to wait for its end. */
    pump();
    if (s3_portal()->ended)
        return;
    assert(s3_portal()->wifi && !s3_portal_pending() && !usb_model_connected());
    if (!network)
        assert(s3_portal()->state == USB_START && !s3_portal()->code[0]);
    drain();
}

/* Nothing of the Portal is left, in its memory or on the stack. */
static void ended(void)
{
    assert(!s3_portal_on() && !s3_portal_runs() && !holds && !refused);
    assert(!services.listeners && !services.udp && !services.tcp && !station.group);
    for (size_t i = 0; i < sizeof memory; ++i)
        assert(!((uint8_t *)&memory)[i]);
}
#endif

/* A host that chose the interface without data has 30 seconds to come back. One that reset the bus
 * has left. */
static void leave(void)
{
    open_link();
    control(1, 11, 0, 1);
    now += 29000;
    pump();
    assert(s3_portal()->state == USB_LISTEN);
    control(1, 11, 1, 1);
    pump();
    control(1, 11, 0, 1);
    now += 29000;
    pump();
    assert(s3_portal()->state == USB_LISTEN);
    now += 1001;
    pump();
    assert(s3_portal()->state == USB_FAILED);
    stop();
    open_link();
    control(1, 11, 0, 1);
    usb_model_event(1 << 12);
    pump();
    assert(s3_portal()->state == USB_FAILED);
    stop();
}

int main(int argc, char **argv)
{
    if (argc > 1)
        for (int i = 0; strcmp(os_language(), argv[1]); ++i)
            assert(i < PORTAL_LANGUAGES && s3_adjust(PREF_LANGUAGE, 1));
    for (int i = 2; i < argc; ++i)
        load_image(argv[i]);
    if (image_count)
        show_image(0);
    files_fixture(true);
    /* A failed entropy source must never put a fixed code on the wire. */
    usb_model_init();
    broken = true;
    s3_portal_open();
    assert(s3_portal()->state == USB_FAILED && !s3_portal()->code[0]);
    stop();
    broken = false;
    /* Only the shell opens it. */
    app = true;
    s3_portal_open();
    assert(s3_portal()->state == USB_FAILED && !s3_portal_on() && !refused);
    s3_portal_close();
    app = false;
    s3_portal_open();
    pump();
    now += 30001;
    pump();
    assert(s3_portal()->state == USB_FAILED);
    stop();
    s3_mirror_shown(&glass.desktop);
    open_link();
    finish();
    while (true) {
        int lo = getchar(), hi = getchar();
        if (hi < 0 || lo < 0)
            break;
        unsigned size = lo | hi << 8;
        if (!size) {
            now += 1000;
        } else if (size == 1) {
            usb_model_event(1 << 12);
        } else if (size == 2) {
            broken = true;
        } else if (size == 3) {
            show_image((shown + 1) % image_count); /* The app was updated. */
        } else if (size == 4) {
            model.disconnected = !model.disconnected;
        } else if (size == 5) {
            for (unsigned i = 0; i < 10; ++i)
                pump();
        } else if (size == 6) {
            /* The card no longer says how much of it is free. */
            s3_files_release();
            memset(files_disk.info, 0, sizeof files_disk.info);
        } else if (size == 7) {
            /* Passwords has been used, and once in the middle of a save. */
            static const char *const vault[][2] = {
                {"/passwords/vault.bin", "SV01"}, {"/passwords/vault.bak", "SV01 before"},
                {"/passwords/vault.tmp", "SV01 not whole"},
            };
            bool made = os_make_folder("/passwords");
            for (unsigned i = 0; made && i < 3; ++i) {
                os_file_t *f = os_open(vault[i][0], OS_WRITE);
                made = f && os_write(f, vault[i][1], strlen(vault[i][1])) && os_close(f);
            }
            assert(made);
        } else if (size == 8) {
            assert(s3_adjust(PREF_VOLUME, -1)); /* With the keys of the device. */
        } else if (size == 9) {
            store_full = !store_full;
        } else if (size == 10) {
            shell.clock_24 = !shell.clock_24; /* Also with the keys. */
        } else if (size == 11) {
            small = !small;
        } else if (size == 12) {
            look(); /* The Portal was left for the launcher and opened again. */
        } else if (size == 13) {
            /* The names in /accounts, which no request may read. */
            char names[256] = "";
            os_entry_t e;
            volume_private = true;
            os_folder_t *folder = os_folder_open("/accounts");
            while (folder && os_folder_next(folder, &e))
                strcat(strcat(names, e.name), "\n");
            if (folder)
                os_folder_close(folder);
            volume_private = false;
            os_file_t *f = os_open("/accounts.txt", OS_WRITE);
            assert(f && os_write(f, names, strlen(names)) && os_close(f));
        } else if (size == 2001) {
            library.each = library.each ? NULL : each;
        } else if (size == 2020) {
            library.allowed = library.allowed ? NULL : all_allowed;
        } else if (size == 2002) {
            stop(); /* The cable, out and in again. */
            open_link();
        } else if (size == 2003) {
            older = !older;
        } else if (size == 2004) {
            app_open();
        } else if (size == 2005) {
            app_use();
        } else if (size == 2006) {
            app_close();
        } else if (size == 2007) {
            /* One that has no files, as without a card. */
            if (!app)
                s3_portal_yield();
            app = !app;
            miss();
        } else if (size == 2008) {
            stop();
            finish();
            continue;
        } else if (size == 2009) {
            wall = INT64_MIN;
        } else if (size == 2013) {
            behind_pin = !behind_pin;
        } else if (size == 2030) {
            glass.moves = !glass.moves;
        } else if (size == 2031) {
            /* A page with a code comes up, or goes: its picture is there first. */
            glass.secret = !glass.secret;
            s3_mirror_moved();
            s3_mirror_shown(&glass.desktop);
        } else if (size == 2032) {
            glass.dark = !glass.dark;
            if (glass.dark)
                s3_mirror_dark();
            else
                s3_mirror_shown(&glass.desktop);
        } else if (size == 2033) {
            glass.shooting = !glass.shooting;
        } else if (size == 2034) {
            for (unsigned i = 0; i < sizeof glass.down; ++i)
                assert(!glass.down[i]); /* Every key that went down is up again. */
            assert(!s3_portal_keys(glass.held));
        } else if (size == 2024) {
            follows = true;
        } else if (size == 2012) {
            later += 60;
        } else if (size == 2010) {
            stop(); /* Two hosts that leave the link, and one that stays. */
            leave();
            open_link();
#ifdef S3_WIFI_SHOWN
        } else if (size == 2011) {
            /* Joined on the device: a name that is no text, and an open one. */
            const link_name_t odd = {.len = 4, .bytes = "\xff\0A\""};
            link_name_t open = {.len = LINK_NAME_MAX};
            memset(open.bytes, 1, LINK_NAME_MAX);
            assert(!s3_wifi_remember(&odd, "long enough") && !s3_wifi_remember(&open, ""));
        } else if (size == 2025) {
            open_air();
        } else if (size == 2023) {
            unplug();
        } else if (size == 2014) {
            join(AIR_ADDRESS);
        } else if (size == 2015) {
            lose();
        } else if (size == 2016) {
            security = (security + 1) % (S3_WIFI_OTHER + 1);
        } else if (size == 2017) {
            now += 60000;
        } else if (size == 2018) {
            allowed = !allowed;
        } else if (size == 2019) {
            join(station.address + 1); /* Another lease. */
        } else if (size == 2026) {
            unreachable = !unreachable;
        } else if (size == 2021) {
            s3_portal_close();
            ended();
        } else if (size == 2022) {
            ended(); /* By itself. */
#endif
        } else if (size == 2000) {
            /* The owner copied two files for Docker there, on a computer. */
            volume_private = true;
            for (unsigned i = 0; i < 2; ++i) {
                os_file_t *f = os_open(i ? "/accounts/dock1.key" : "/accounts/dock1.ca", OS_WRITE);
                assert(f && os_write(f, "-----", 5) && os_close(f));
            }
            volume_private = false;
#ifdef S3_WIFI_SHOWN
        } else if (on_air) {
            assert(size >= 14 && size <= IP_FRAME && fread(input, 1, size, stdin) == size);
            arrived = input;
            arrived_size = size;
#endif
        } else {
            /* With the top bit, one more frame follows in the same block. */
            enum { FIRST = 12 + 8 + 4 * (NCM_FRAMES + 1) };
            static const uint8_t header[16] = {'N','C','M','H',12,0,1,0,0,0,12,0,'N','C','M','0'};
            memset(input, 0, FIRST);
            memcpy(input, header, sizeof header);
            unsigned at = FIRST, count = 0;
            for (bool more = true; more; ++count) {
                if (count) {
                    size = getchar();
                    size |= (unsigned)getchar() << 8;
                }
                more = size & 0x8000;
                size &= 0x7fff;
                assert(count < NCM_FRAMES && size >= 14 && size <= NCM_FRAME && at + size <= sizeof input);
                uint8_t *entry = input + 20 + 4 * count;
                entry[0] = at;
                entry[1] = at >> 8;
                entry[2] = size;
                entry[3] = size >> 8;
                assert(fread(input + at, 1, size, stdin) == size);
                at += size;
            }
            size = 12 + 4 * (count + 1);
            input[16] = size;
            size = at;
            input[8] = size;
            input[9] = size >> 8;
            for (unsigned off = 0; off <= size; off += 64) {
                unsigned part = size - off < 64 ? size - off : 64;
                /* The host asks again while the endpoint is not ready. */
                for (unsigned wait = 0; !usb_model_bulk(input + off, part); pump())
                    assert(++wait < 100);
                pump();
            }
        }
        drain();
        finish();
    }
#ifdef S3_WIFI_SHOWN
    if (on_air) {
        s3_portal_close();
        ended();
        return 0;
    }
#endif
    stop();
    return 0;
}
