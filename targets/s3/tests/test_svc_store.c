/* The native Store and system update over the network, on host fibers,
 * against a local OpenSSL server. Under AddressSanitizer and UBSan.
 *
 * The update signing key is made for each build into the build folder
 * (tests/device/svc_store/keys.py). Only this test build trusts it, as
 * SUMIOS_TEST_KEY after the release keys. The server's CA is made here for
 * each run and trusted through SVC_TEST_TRUST. */
#include <netinet/in.h>
#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
/* glibc's <netinet/in.h> defines the IP_MTU socket option, which this test
 * does not use and which would replace the stack's IP_MTU in ip.h. */
#undef IP_MTU
#include "test.h"
#include "tls_chain.h"
#include "svc_posix.h"
#include "../fiber.h"
#include "../svc/app_store.h"
#include "../svc/net.h"
#include "../svc/svc.h"
#include "../svc/system_update.h"
#include "../svc/tasks.h"
#include "../../../sdk/package.h"
#include "board/keyboard.h"
#include "radio/radio.h"
#include "system/settings.h"
#include "update/keys.h"
#include "update/update.h"

#ifndef SVC_TEST_KEY_FILE
#error "the build passes the per-build signing key"
#endif

enum { DAY = 86400 };

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: required %s\n", __FILE__, __LINE__, #cond); \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

/* ---- Server ------------------------------------------------------------ */

enum { RESOURCES = 8, BODY_MAX = 600 * 1024 };

typedef struct {
    char path[200];
    int status;
    size_t at, size;
    size_t cut;      /* close after this many body bytes, without close_notify */
    int stall_ms;    /* wait this long before the body */
} resource_t;

typedef struct {
    resource_t r[RESOURCES];
    volatile unsigned count, requests;
    size_t used;
    uint8_t bodies[BODY_MAX];
} shared_t;

static shared_t *shared;
static pid_t server_pid;
static uint16_t server_port;

static void serve_clear(void)
{
    shared->count = 0;
    shared->used = 0;
    shared->requests = 0;
}

static resource_t *serve(const char *path, int status, const void *body, size_t size)
{
    REQUIRE(shared->count < RESOURCES && size <= BODY_MAX - shared->used);
    resource_t *r = &shared->r[shared->count++];
    *r = (resource_t){.status = status, .at = shared->used, .size = size};
    snprintf(r->path, sizeof r->path, "%s", path);
    if (size)
        memcpy(shared->bodies + shared->used, body, size);
    shared->used += size;
    return r;
}

static void out(SSL *ssl, const void *s, size_t n)
{
    const uint8_t *p = s;
    while (n) {
        int w = SSL_write(ssl, p, n > 16384 ? 16384 : (int)n);
        if (w <= 0)
            return;
        p += w;
        n -= (size_t)w;
    }
}

static void handle(SSL_CTX *ctx, int fd)
{
    SSL *ssl = SSL_new(ctx);
    SSL_set_fd(ssl, fd);
    if (SSL_accept(ssl) != 1) {
        SSL_free(ssl);
        return;
    }
    char head[2048];
    size_t n = 0;
    while (n < sizeof head - 1 && (n < 4 || memcmp(head + n - 4, "\r\n\r\n", 4))) {
        if (SSL_read(ssl, head + n, 1) <= 0)
            break;
        head[++n] = 0;
    }
    head[n] = 0;
    shared->requests++;
    char path[200] = "";
    sscanf(head, "GET %199s ", path);
    const resource_t *found = NULL;
    for (unsigned i = 0; i < shared->count; ++i)
        if (!strcmp(shared->r[i].path, path))
            found = &shared->r[i];
    char line[256];
    if (!found || found->status != 200) {
        int status = found ? found->status : 404;
        snprintf(line, sizeof line, "HTTP/1.1 %d X\r\nContent-Length: 0\r\n\r\n", status);
        out(ssl, line, strlen(line));
    } else {
        snprintf(line, sizeof line, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\n\r\n", found->size);
        out(ssl, line, strlen(line));
        if (found->stall_ms)
            usleep((useconds_t)found->stall_ms * 1000);
        size_t send = found->cut ? found->cut : found->size;
        out(ssl, shared->bodies + found->at, send);
        if (found->cut) {
            SSL_free(ssl);
            return;
        }
    }
    SSL_shutdown(ssl);
    SSL_free(ssl);
}

static void serve_forever(int listener, SSL_CTX *ctx)
{
    signal(SIGPIPE, SIG_IGN);
    for (;;) {
        int fd = accept(listener, NULL, NULL);
        if (fd < 0)
            continue;
        handle(ctx, fd);
        close(fd);
    }
}

/* A failed REQUIRE must not leave the server holding the output open. */
static void stop_server(void)
{
    if (server_pid > 0) {
        kill(server_pid, SIGTERM);
        waitpid(server_pid, NULL, 0);
        server_pid = 0;
    }
}

static void start_server(const char *cert, const char *key)
{
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    REQUIRE(ctx);
    SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION);
    REQUIRE(SSL_CTX_set_ciphersuites(ctx, "TLS_CHACHA20_POLY1305_SHA256"));
    REQUIRE(SSL_CTX_set1_groups_list(ctx, "X25519"));
    REQUIRE(SSL_CTX_use_certificate_file(ctx, cert, SSL_FILETYPE_PEM) == 1);
    REQUIRE(SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) == 1);
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET};
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof a;
    REQUIRE(listener >= 0 && !bind(listener, (struct sockaddr *)&a, sizeof a) && !listen(listener, 8));
    REQUIRE(!getsockname(listener, (struct sockaddr *)&a, &size));
    server_port = ntohs(a.sin_port);
    fflush(stdout);
    server_pid = fork();
    REQUIRE(server_pid >= 0);
    if (!server_pid) {
        serve_forever(listener, ctx);
        _exit(0);
    }
    close(listener);
    SSL_CTX_free(ctx);
    atexit(stop_server);
}

/* ---- Platform hooks ------------------------------------------------------ */

static bool link_online = true, clock_set = true;
static int64_t clock_offset;
static unsigned holds, wakes;
static settings_t settings = {.wifi = true};

void svc_random(void *bytes, size_t size)
{
    REQUIRE(RAND_bytes(bytes, (int)size) == 1);
}

int64_t svc_utc(void)
{
    return clock_set ? time(NULL) + clock_offset : 0;
}

bool svc_net_online(void)
{
    return link_online;
}

bool svc_net_clock_set(void)
{
    return clock_set;
}

void wifi_hold(void)
{
    ++holds;
}

void wifi_release(void)
{
    REQUIRE(holds);
    --holds;
}

const settings_t *settings_current(void)
{
    return &settings;
}

void keyboard_wake(void)
{
    ++wakes;
}

/* ---- Running the tasks -------------------------------------------------- */

static uint32_t virtual_ms;

static uint32_t real_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

/* Step the pool until no task is alive. poke runs between steps. */
static void drive(void (*poke)(void))
{
    uint32_t start = real_ms(), base = virtual_ms;
    for (;;) {
        virtual_ms = base + (real_ms() - start) * 10;
        if (poke)
            poke();
        if (!svc_tasks_step(virtual_ms))
            break;
        REQUIRE(real_ms() - start < 60000);
        if (svc_tasks_due(virtual_ms))
            usleep(300);
    }
    CHECK_EQ(svc_posix_open_count(), 0);
    CHECK_EQ(holds, 0);
}

/* ---- Signing with the per-build key ------------------------------------- */

static EVP_PKEY *signer;
static int key_index;

static void sha256(const void *data, size_t n, uint8_t out[32])
{
    unsigned size = 32;
    REQUIRE(EVP_Digest(data, n, out, &size, EVP_sha256(), NULL) == 1);
}

static void sign(const uint8_t digest[32], uint8_t rs[64])
{
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new(signer, NULL);
    uint8_t der[80];
    size_t n = sizeof der;
    REQUIRE(ctx && EVP_PKEY_sign_init(ctx) == 1 && EVP_PKEY_sign(ctx, der, &n, digest, 32) == 1);
    EVP_PKEY_CTX_free(ctx);
    const uint8_t *p = der;
    ECDSA_SIG *s = d2i_ECDSA_SIG(NULL, &p, (long)n);
    REQUIRE(s);
    REQUIRE(BN_bn2binpad(ECDSA_SIG_get0_r(s), rs, 32) == 32);
    REQUIRE(BN_bn2binpad(ECDSA_SIG_get0_s(s), rs + 32, 32) == 32);
    ECDSA_SIG_free(s);
}

static void hex(char *out, const uint8_t *bytes, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        snprintf(out + 2 * i, 3, "%02x", bytes[i]);
}

/* ---- Flash and the running system for the update ------------------------ */

enum { FLASH = 8 << 20 };
static uint8_t *flash;
static bool flash_broken;

static bool flash_read(uint32_t at, void *out_bytes, unsigned n)
{
    if (at > FLASH || n > FLASH - at)
        return false;
    memcpy(out_bytes, flash + at, n);
    return true;
}

static bool flash_program(uint32_t at, const void *bytes, unsigned n)
{
    if (flash_broken || at > FLASH || n > FLASH - at || n > OTA_PAGE || at % OTA_PAGE + n > OTA_PAGE)
        return false;
    for (unsigned i = 0; i < n; ++i)
        flash[at + i] &= ((const uint8_t *)bytes)[i];
    return true;
}

static bool flash_erase(uint32_t at)
{
    if (flash_broken || at % OTA_SECTOR || at >= FLASH)
        return false;
    memset(flash + at, 0xff, OTA_SECTOR);
    return true;
}

static const ota_io_t flash_io = {flash_read, flash_program, flash_erase};
static ota_running_t running;
static int battery = 80;

static int battery_percent(void)
{
    return battery;
}

static const svc_update_board_t update_board = {
    .io = &flash_io, .running = &running, .built = 1700000000, .battery = battery_percent,
};

/* ---- Fixtures for the update --------------------------------------------- */

enum { IMAGE = IMAGE_LIMIT + 4096, FILE_SIZE = OTA_PAGE + IMAGE };
static uint8_t file[FILE_SIZE];
static char offer_text[UPDATE_TEXT_MAX];
static size_t offer_size;
static uint8_t offer_sig[UPDATE_SIGNATURE];

#define NEXT "0.1.0-alpha.7"
#define IMAGE_URL "https://updates.example.test/s3/next.s3u"

/* A native update for the running catalog. sign_header false leaves a
 * signature from another key. */
static void make_file(const char *v, bool sign_header)
{
    uint8_t *image = file + OTA_PAGE;
    for (unsigned i = 0; i < IMAGE; ++i)
        image[i] = (uint8_t)(i * 31 + 7);
    memset(image, 0, 48);
    image[0] = 0xe9;
    image[1] = 2;
    image[12] = 9;
    image[13] = 0;
    memcpy(image + 32, "S3MAP001", 8);
    uint32_t length = IMAGE - IMAGE_LIMIT;
    memcpy(image + 40, &length, 4);
    ota_header_t h = {0};
    memcpy(h.magic, "SumiOS S3 OTA 01", 16);
    memcpy(h.board, "cardputer-adv", 13);
    snprintf(h.version, sizeof h.version, "%s", v);
    h.key = (uint32_t)key_index;
    h.layout = 1;
    h.size = IMAGE;
    h.resident.size = 4096;
    s3_sha256_t r;
    s3_sha256_begin(&r);
    s3_sha256_add(&r, image, 4096);
    uint8_t ignored[32];
    s3_sha256_end(&r, ignored);
    memcpy(h.resident.digest, r.state, 32);
    sha256(image, IMAGE, h.digest);
    memcpy(h.apps, running.apps, 32);
    uint8_t digest[32];
    sha256(&h, offsetof(ota_header_t, signature), digest);
    sign(digest, h.signature);
    if (!sign_header)
        h.signature[10] ^= 1;
    memcpy(file, &h, sizeof h);
}

/* The channel's description of `file`, signed. */
static void make_offer(const char *v, uint32_t size, const char *board, int64_t expires)
{
    uint8_t digest[32];
    char sha[65];
    sha256(file, FILE_SIZE, digest);
    hex(sha, digest, 32);
    int n = snprintf(offer_text, sizeof offer_text,
                     "{\"format\":1,\"version\":\"%s\",\"board\":\"%s\",\"api_min\":1,\"api_max\":4,"
                     "\"size\":%u,\"sha256\":\"%s\",\"url\":\"%s\",\"notes\":[\"Faster.\"],"
                     "\"expires\":%lld}",
                     v, board, (unsigned)size, sha, IMAGE_URL, (long long)expires);
    REQUIRE(n > 0 && (size_t)n < sizeof offer_text);
    offer_size = (size_t)n;
    sha256(offer_text, offer_size, digest);
    offer_sig[0] = 1;
    offer_sig[1] = (uint8_t)key_index;
    sign(digest, offer_sig + 2);
}

static resource_t *image_resource;

static void serve_update(void)
{
    serve_clear();
    serve("/Arkazzae/SumiOS/HEAD/updates/s3-test.json", 200, offer_text, offer_size);
    serve("/Arkazzae/SumiOS/HEAD/updates/s3-test.json.sig", 200, offer_sig, sizeof offer_sig);
    image_resource = serve("/s3/next.s3u", 200, file, FILE_SIZE);
}

static void reset_flash(void)
{
    memset(flash, 0xff, FLASH);
    flash_broken = false;
}

static bool meta_blank(void)
{
    for (unsigned i = 0; i < OTA_SECTOR; ++i)
        if (flash[OTA_META_B + i] != 0xff)
            return false;
    return true;
}

static link_update_t update_seen;

static link_update_t update_facts_now(void)
{
    svc_update_facts(&update_seen);
    return update_seen;
}

static link_update_t look(void)
{
    REQUIRE(svc_update_look());
    drive(NULL);
    return update_facts_now();
}

static link_update_t install(void (*poke)(void))
{
    REQUIRE(svc_update_install());
    drive(poke);
    return update_facts_now();
}

static void stop_when_writing(void)
{
    if (update_facts_now().percent >= 1)
        svc_update_stop();
}

static void updates(void)
{
    int64_t later = time(NULL) + 30 * DAY;
    make_file(NEXT, true);
    make_offer(NEXT, FILE_SIZE, SVC_UPDATE_BOARD, later);

    /* Good path: offered, written, checked, then chosen. */
    reset_flash();
    serve_update();
    link_update_t f = look();
    CHECK_EQ(f.state, LINK_UPDATE_FOUND);
    CHECK(!strcmp(f.version, NEXT) && f.notes == 1 && !strcmp(f.note[0], "Faster.") && !f.failed);
    CHECK(meta_blank());
    f = install(NULL);
    CHECK_EQ(f.state, LINK_UPDATE_RESTARTING);
    CHECK_EQ(f.percent, 100);
    CHECK(!memcmp(flash + OTA_META_B, file, OTA_PAGE));
    CHECK(!memcmp(flash + OTA_B, file + OTA_PAGE, IMAGE));
    /* Written and chosen, not tried: another install must wait for the reset. */
    CHECK_EQ(look().state, LINK_UPDATE_FOUND);
    f = install(NULL);
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_NOT_NOW);
    /* Tried and never confirmed: only offered when asked, and marked. */
    uint32_t mark = OTA_MARK;
    memcpy(flash + OTA_META_B + OTA_TRIED, &mark, 4);
    f = look();
    CHECK(f.state == LINK_UPDATE_FOUND && f.failed);
    /* On trial itself: nothing installs until the runtime confirms it. */
    running.state = OTA_TRIAL;
    f = look();
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_NOT_NOW);
    running.state = OTA_FACTORY;

    /* A bad signature on the description: nothing is written. */
    reset_flash();
    offer_sig[20] ^= 1;
    serve_update();
    f = look();
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_UNTRUSTED);
    offer_sig[20] ^= 1;

    /* An image header signed by nobody this build trusts. */
    make_file(NEXT, false);
    make_offer(NEXT, FILE_SIZE, SVC_UPDATE_BOARD, later);
    serve_update();
    CHECK_EQ(look().state, LINK_UPDATE_FOUND);
    f = install(NULL);
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_UNTRUSTED);
    CHECK(meta_blank());
    make_file(NEXT, true);
    make_offer(NEXT, FILE_SIZE, SVC_UPDATE_BOARD, later);

    /* A truncated download: the slot is never chosen. */
    serve_update();
    CHECK_EQ(look().state, LINK_UPDATE_FOUND);
    image_resource->cut = FILE_SIZE / 2;
    f = install(NULL);
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_DOWNLOAD);
    CHECK(meta_blank());

    /* A byte of the image changed on the way: wrong hash, not chosen. */
    serve_update();
    CHECK_EQ(look().state, LINK_UPDATE_FOUND);
    shared->bodies[image_resource->at + OTA_PAGE + 70000] ^= 1;
    f = install(NULL);
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_DAMAGED);
    CHECK(meta_blank());

    /* The description matches the file but the image is not the one its
     * signed header names: the native verifier refuses at the end. */
    file[OTA_PAGE + 70000] ^= 1;
    make_offer(NEXT, FILE_SIZE, SVC_UPDATE_BOARD, later);
    serve_update();
    CHECK_EQ(look().state, LINK_UPDATE_FOUND);
    f = install(NULL);
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_DAMAGED);
    CHECK(meta_blank());
    file[OTA_PAGE + 70000] ^= 1;
    make_offer(NEXT, FILE_SIZE, SVC_UPDATE_BOARD, later);

    /* Server errors. */
    serve_clear();
    f = look();
    CHECK_EQ(f.state, LINK_UPDATE_NEWEST); /* nothing published */
    serve_clear();
    serve("/Arkazzae/SumiOS/HEAD/updates/s3-test.json", 500, NULL, 0);
    f = look();
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_DOWNLOAD);
    serve_update();
    CHECK_EQ(look().state, LINK_UPDATE_FOUND);
    image_resource->status = 503;
    f = install(NULL);
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_DOWNLOAD);
    CHECK(meta_blank());

    /* Cancellation in the middle of the image. */
    serve_update();
    CHECK_EQ(look().state, LINK_UPDATE_FOUND);
    f = install(stop_when_writing);
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_STOPPED);
    CHECK(meta_blank());
    /* And during a stall, before any byte of the body. */
    serve_update();
    CHECK_EQ(look().state, LINK_UPDATE_FOUND);
    image_resource->stall_ms = 1500;
    REQUIRE(svc_update_install());
    for (int i = 0; i < 40; ++i) {
        virtual_ms += 10;
        svc_tasks_step(virtual_ms);
        usleep(2000);
    }
    svc_update_stop();
    drive(NULL);
    f = update_facts_now();
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_STOPPED);
    CHECK(meta_blank());

    /* No space: an image larger than a slot is refused at the look. */
    make_offer(NEXT, OTA_PAGE + OTA_LIMIT + 16, SVC_UPDATE_BOARD, later);
    serve_update();
    f = look();
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_TOO_LARGE);
    /* Another board, an expired list, no clock, no battery, offline. */
    make_offer(NEXT, FILE_SIZE, "cardputer-adv", later);
    serve_update();
    f = look();
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_OTHER_BOARD);
    make_offer(NEXT, FILE_SIZE, SVC_UPDATE_BOARD, time(NULL) - DAY);
    serve_update();
    f = look();
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_STALE);
    make_offer(NEXT, FILE_SIZE, SVC_UPDATE_BOARD, later);
    serve_update();
    CHECK_EQ(look().state, LINK_UPDATE_FOUND);
    battery = 10;
    f = install(NULL);
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_BATTERY);
    battery = 80;
    link_online = false;
    f = look();
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_OFFLINE);
    link_online = true;
    /* The same version as the running one is never offered. */
    make_file("0.1.0-alpha.6", true);
    make_offer("0.1.0-alpha.6", FILE_SIZE, SVC_UPDATE_BOARD, later);
    serve_update();
    CHECK_EQ(look().state, LINK_UPDATE_NEWEST);
    /* A flash that cannot be written: the header page fails. */
    make_file(NEXT, true);
    make_offer(NEXT, FILE_SIZE, SVC_UPDATE_BOARD, later);
    serve_update();
    CHECK_EQ(look().state, LINK_UPDATE_FOUND);
    flash_broken = true;
    f = install(NULL);
    CHECK(f.state == LINK_UPDATE_FAILED && f.why == LINK_UPDATE_FLASH);
    flash_broken = false;
    /* The daily look offers quietly and never starts an install. */
    reset_flash();
    serve_update();
    update_facts_now();
    svc_update_daily(1000);
    drive(NULL);
    CHECK(svc_update_facts(&f) && f.state == LINK_UPDATE_FOUND);
    svc_update_daily(2000); /* not a day later */
    CHECK(!svc_update_busy());
    CHECK(meta_blank());
}

/* ---- The Store ------------------------------------------------------------ */

static const char *const names[] = {"qr", "level", "snake"};
enum { PACKAGES = 3, PACKAGE = 6000 };
static uint8_t packages[PACKAGES][PACKAGE];
static image_t pins[PACKAGES];
static uint8_t staged[PACKAGES][PACKAGE];
static bool present[PACKAGES], lend = true, stage_fails;
static uint8_t page[OS_APP_PAGE];
static unsigned stages;

static const image_t *pin(unsigned i)
{
    return i < PACKAGES ? &pins[i] : NULL;
}

static bool is_present(unsigned i)
{
    return i < PACKAGES && present[i];
}

static uint8_t *buffer(unsigned size)
{
    return lend && size <= sizeof page ? page : NULL;
}

static bool stage(unsigned i, const uint8_t *bytes)
{
    ++stages;
    if (stage_fails || i >= PACKAGES)
        return false;
    memcpy(staged[i], bytes, pins[i].size);
    present[i] = true;
    return true;
}

static const svc_store_board_t store_board = {
    .names = names, .count = PACKAGES, .pin = pin, .present = is_present,
    .buffer = buffer, .stage = stage,
};

static void make_package(unsigned i, const char *v)
{
    uint8_t *p = packages[i];
    for (unsigned k = 0; k < PACKAGE; ++k)
        p[k] = (uint8_t)(k * 13 + i);
    os_package_t h = {.magic = OS_PACKAGE_MAGIC, .format = 1, .header = sizeof h, .size = PACKAGE,
                      .api = 4};
    snprintf(h.id, sizeof h.id, "%s", names[i]);
    snprintf(h.version, sizeof h.version, "%s", v);
    memcpy(p, &h, sizeof h);
    uint8_t d[32];
    sha256(p, PACKAGE, d);
    pins[i].size = PACKAGE;
    for (unsigned w = 0; w < 8; ++w)
        pins[i].digest[w] = (uint32_t)d[4 * w] << 24 | (uint32_t)d[4 * w + 1] << 16 |
                            (uint32_t)d[4 * w + 2] << 8 | d[4 * w + 3];
}

static char index_text[8192];
static size_t index_size;

static void version_json(char *out, size_t room, const char *v, unsigned api, unsigned size,
                         const uint8_t *bytes, const char *file_name)
{
    uint8_t d[32];
    char sha[65];
    sha256(bytes, size, d);
    hex(sha, d, 32);
    snprintf(out, room,
             "{\"version\":\"%s\",\"api\":%u,\"size\":%u,\"sha256\":\"%s\",\"file\":\"%s\","
             "\"network\":{\"hosts\":[\"a.example.com\",\"{server}\"],\"account\":\"server token*\"},"
             "\"icon\":[]}",
             v, api, size, sha, file_name);
}

/* level: a version for a newer interface first, then the pinned one,
 * relative. qr: pinned, at another host. snake: not the pinned bytes.
 * other: not pinned at all. Two broken apps that do not count. */
static void make_index(bool twice)
{
    static uint8_t other[PACKAGE];
    char a[500], b[500], c[500], d[500], e[500];
    version_json(a, sizeof a, "2.0.0", 9, PACKAGE, other, "store/level/2.0.0.app");
    version_json(b, sizeof b, "1.1.0", 4, PACKAGE, packages[1], "store/level/1.1.0.app");
    version_json(c, sizeof c, "1.0.0", 4, PACKAGE, packages[0], "https://mirror.example.test/qr.app");
    version_json(d, sizeof d, "3.0.0", 4, PACKAGE, other, "store/snake/3.0.0.app");
    version_json(e, sizeof e, "1.0.0", 3, PACKAGE, other, "store/other/1.0.0.app");
    int n = snprintf(index_text, sizeof index_text,
                     "{\"format\":1,\"name\":\"Test\",\"apps\":["
                     "{\"id\":\"level\",\"name\":\"Level\",\"names\":{\"pl\":\"Poziom\"},"
                     "\"summary\":\"x\",\"group\":\"none\",\"versions\":[%s,%s]},"
                     "{\"id\":\"qr\",\"name\":\"QR\",\"versions\":[%s]},"
                     "{\"id\":\"snake\",\"name\":\"Snake\",\"versions\":[%s]},"
                     "{\"id\":\"other\",\"name\":\"Other\",\"versions\":[%s]},"
                     "{\"id\":\"Bad!\",\"name\":\"Bad\",\"versions\":[%s]},"
                     "{\"id\":\"noname\",\"versions\":[%s]}%s%s%s]}",
                     a, b, c, d, e, e, e, twice ? ",{\"id\":\"qr\",\"name\":\"QR\",\"versions\":[" : "",
                     twice ? c : "", twice ? "]}" : "");
    REQUIRE(n > 0 && (size_t)n < sizeof index_text);
    index_size = (size_t)n;
}

static resource_t *level_resource;

static void serve_store(void)
{
    serve_clear();
    serve("/Arkazzae/SumiOS/HEAD/sumios.json", 200, index_text, index_size);
    level_resource = serve("/Arkazzae/SumiOS/HEAD/store/level/1.1.0.app", 200, packages[1], PACKAGE);
    serve("/qr.app", 200, packages[0], PACKAGE);
}

static link_store_t store_seen;

static link_store_t store_now(void)
{
    svc_store_facts(&store_seen);
    return store_seen;
}

static link_store_t store_look(void)
{
    REQUIRE(svc_store_look(NULL));
    drive(NULL);
    return store_now();
}

static link_store_t store_install(unsigned i, void (*poke)(void))
{
    link_store_t f = store_now();
    REQUIRE(svc_store_install(i, f.token));
    drive(poke);
    return store_now();
}

/* While it reads the list again for the address. */
static unsigned pokes;

static void stop_store_when_downloading(void)
{
    if (++pokes == 20)
        svc_store_stop();
}

static void forget(void)
{
    memset(present, 0, sizeof present);
    memset(staged, 0, sizeof staged);
    stages = 0;
}

static void store(void)
{
    make_package(0, "1.0.0");
    make_package(1, "1.1.0");
    make_package(2, "3.0.0");
    make_index(false);
    serve_store();

    /* The list: only the pinned packages are installable. */
    link_store_t f = store_look();
    CHECK_EQ(f.state, LINK_STORE_READY);
    CHECK_EQ(f.total, 4);
    CHECK_EQ(f.count, 3);
    CHECK(f.token && !f.apps);
    const svc_store_offer_t *o = svc_store_offer(1);
    CHECK(o && o->state == LINK_APP_NEW && !strcmp(o->version, "1.1.0"));
    CHECK(svc_store_offer(0)->state == LINK_APP_NEW);
    CHECK(svc_store_offer(2)->state == LINK_APP_TOO_NEW);
    CHECK(!svc_store_install(2, f.token));
    CHECK(!svc_store_install(1, f.token + 1));

    /* Good path, relative to the source and at another host. */
    f = store_install(1, NULL);
    CHECK_EQ(f.state, LINK_STORE_DONE);
    CHECK_EQ(f.done, PACKAGE);
    CHECK(!memcmp(staged[1], packages[1], PACKAGE));
    CHECK(svc_store_offer(1)->state == LINK_APP_INSTALLED);
    CHECK(!svc_store_install(1, f.token)); /* installed already */
    f = store_install(0, NULL);
    CHECK_EQ(f.state, LINK_STORE_DONE);
    CHECK(!memcmp(staged[0], packages[0], PACKAGE));
    /* A new look sees both installed. */
    f = store_look();
    CHECK(svc_store_offer(0)->state == LINK_APP_INSTALLED &&
          svc_store_offer(1)->state == LINK_APP_INSTALLED);
    forget();

    /* A wrong hash: the bytes are not the pinned package. */
    f = store_look();
    shared->bodies[level_resource->at + 3000] ^= 1;
    f = store_install(1, NULL);
    CHECK(f.state == LINK_STORE_FAILED && f.why == LINK_STORE_DAMAGED);
    CHECK_EQ(stages, 0);

    /* A truncated download. */
    serve_store();
    f = store_look();
    level_resource->cut = PACKAGE / 2;
    f = store_install(1, NULL);
    CHECK(f.state == LINK_STORE_FAILED && f.why == LINK_STORE_CUT);
    CHECK_EQ(stages, 0);

    /* Server errors: the list, then the package. */
    serve_clear();
    f = store_look();
    CHECK_EQ(f.state, LINK_STORE_UNREACHABLE);
    serve_store();
    f = store_look();
    level_resource->status = 500;
    f = store_install(1, NULL);
    CHECK(f.state == LINK_STORE_FAILED && f.why == LINK_STORE_CUT);
    serve_store();
    f = store_look();
    level_resource->status = 404;
    f = store_install(1, NULL);
    CHECK(f.state == LINK_STORE_FAILED && f.why == LINK_STORE_DAMAGED);
    /* The list changed between the look and the install. */
    serve_store();
    f = store_look();
    make_package(1, "1.1.1");
    make_index(false);
    serve_store();
    f = store_install(1, NULL);
    CHECK(f.state == LINK_STORE_FAILED && f.why == LINK_STORE_DAMAGED);
    make_package(1, "1.1.0");
    make_index(false);
    CHECK_EQ(stages, 0);

    /* A header that does not name the offer, although its bytes are pinned. */
    make_package(1, "9.9.9");
    {
        char a[500];
        version_json(a, sizeof a, "1.1.0", 4, PACKAGE, packages[1], "store/level/1.1.0.app");
        int n = snprintf(index_text, sizeof index_text,
                         "{\"format\":1,\"apps\":[{\"id\":\"level\",\"name\":\"Level\",\"versions\":[%s]}]}", a);
        index_size = (size_t)n;
    }
    serve_store();
    f = store_look();
    CHECK(svc_store_offer(1)->state == LINK_APP_NEW);
    f = store_install(1, NULL);
    CHECK(f.state == LINK_STORE_FAILED && f.why == LINK_STORE_DAMAGED);
    make_package(1, "1.1.0");
    make_index(false);

    /* Cancellation on the way, and during a stall. */
    serve_store();
    f = store_look();
    level_resource->stall_ms = 0;
    f = store_install(1, stop_store_when_downloading);
    CHECK(f.state == LINK_STORE_FAILED && f.why == LINK_STORE_STOPPED);
    serve_store();
    f = store_look();
    level_resource->stall_ms = 1500;
    REQUIRE(svc_store_install(1, f.token));
    for (int i = 0; i < 40; ++i) {
        virtual_ms += 10;
        svc_tasks_step(virtual_ms);
        usleep(2000);
    }
    svc_store_stop();
    drive(NULL);
    f = store_now();
    CHECK(f.state == LINK_STORE_FAILED && f.why == LINK_STORE_STOPPED);
    CHECK_EQ(stages, 0);

    /* No room: the page is lent elsewhere, or the provisioned slot refuses. */
    serve_store();
    f = store_look();
    lend = false;
    f = store_install(1, NULL);
    CHECK(f.state == LINK_STORE_FAILED && f.why == LINK_STORE_NO_ROOM);
    CHECK_EQ(f.need_kb, (PACKAGE + 1023) / 1024);
    lend = true;
    stage_fails = true;
    f = store_install(1, NULL);
    CHECK(f.state == LINK_STORE_FAILED && f.why == LINK_STORE_NO_ROOM);
    stage_fails = false;

    /* Offline, and an index that offers one package twice. */
    link_online = false;
    f = store_look();
    CHECK_EQ(f.state, LINK_STORE_OFFLINE);
    link_online = true;
    make_index(true);
    serve_store();
    f = store_look();
    CHECK_EQ(f.state, LINK_STORE_READY);
    CHECK(svc_store_offer(0)->state == LINK_APP_TOO_NEW && !svc_store_install(0, f.token));
    /* Other sources: only https and a folder. */
    CHECK(!svc_store_look("http://example.test/"));
    CHECK(!svc_store_look("https://example.test"));
    svc_store_close();
    f = store_now();
    CHECK_EQ(f.state, LINK_STORE_CLOSED);
    CHECK(!svc_store_offer(0));
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    shared = mmap(NULL, sizeof *shared, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    REQUIRE(shared != MAP_FAILED);
    flash = malloc(FLASH);
    REQUIRE(flash);
    FILE *k = fopen(SVC_TEST_KEY_FILE, "r");
    REQUIRE(k && (signer = PEM_read_PrivateKey(k, NULL, NULL, NULL)));
    fclose(k);
    key_index = (int)(sizeof KEYS / sizeof *KEYS) - 1;
    REQUIRE(key_index >= 2);

    int64_t now = time(NULL);
    chain_spec_t authority = {
        .name = "SumiOS store test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY,
    };
    chain_spec_t service = {
        .name = "raw.githubusercontent.com",
        .san = "DNS:raw.githubusercontent.com,DNS:updates.example.test,DNS:mirror.example.test",
        .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature",
        .purpose = "serverAuth", .from = now - DAY, .until = now + 90 * DAY,
    };
    chain_cert_t ca, leaf;
    REQUIRE(chain_make(&ca, &authority, NULL) && chain_make(&leaf, &service, &ca));
    svc_trust_test_ca(ca.der, ca.size);
    /* The server's files go next to the signing key, in the build folder. */
    char dir[200], cert[sizeof dir + 16], key[sizeof dir + 16];
    snprintf(dir, sizeof dir, "%s", SVC_TEST_KEY_FILE);
    char *slash = strrchr(dir, '/');
    REQUIRE(slash);
    *slash = 0;
    snprintf(cert, sizeof cert, "%s/leaf.pem", dir);
    snprintf(key, sizeof key, "%s/leaf.key", dir);
    REQUIRE(chain_write(&leaf, cert, key));
    start_server(cert, key);
    unlink(cert);
    unlink(key);
    static const char *const hosts[] = {"raw.githubusercontent.com", "updates.example.test",
                                        "mirror.example.test"};
    for (size_t i = 0; i < 3; ++i)
        svc_posix_route(hosts[i], 443, server_port);

    running = (ota_running_t){.state = OTA_FACTORY, .slot = OTA_A, .version = "0.1.0-alpha.6"};
    memset(running.apps, 0x5a, sizeof running.apps);
    svc_update_bind(&update_board);
    svc_store_bind(&store_board);
    updates();
    store();
    printf("connections made %u, wakes %u\n", svc_posix_connections(), wakes);

    stop_server();
    EVP_PKEY_free(signer);
    chain_free(&ca);
    chain_free(&leaf);
    free(flash);
    if (!test_failures)
        puts("store and update over the network pass");
    TEST_END();
}
