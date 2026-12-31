/* The native system update over the network, on host fibers, against a local
 * OpenSSL server. Under AddressSanitizer and UBSan.
 *
 * The update signing key is made for each build into the build folder
 * (tests/device/svc_store/keys.py). Only this test build trusts it, as
 * SUMIOS_TEST_KEY after the release keys. The server's CA is made here for
 * each run and trusted through SVC_TEST_TRUST. */
#include "test.h"
#include "svc_server.h"
#include "../svc/app_store.h"
#include "../svc/system_update.h"

/* ---- Flash and the running system for the update ------------------------ */

bool svc_store_busy(void)
{
    return false;
}

static bool guest_works;
bool s3_home_storage_busy(void)
{
    return guest_works;
}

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
    CHECK(!svc_update_busy() && svc_update_holds()); /* The slot is taken until the restart. */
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
    /* Nothing begins while the boot menu works. The daily look comes back in an hour. */
    CHECK(!svc_update_holds());
    guest_works = true;
    CHECK(!svc_update_look() && !svc_update_install() && !svc_update_holds());
    svc_update_daily(100000);
    CHECK(!svc_update_busy() && meta_blank());
    guest_works = false;
    svc_update_daily(103599);
    CHECK(!svc_update_busy());
    svc_update_daily(103600);
    CHECK(svc_update_busy() && svc_update_holds());
    drive(NULL);
    CHECK(!svc_update_holds());
}

int main(void)
{
    flash = malloc(FLASH);
    REQUIRE(flash);
    begin_server();

    running = (ota_running_t){.state = OTA_FACTORY, .slot = OTA_A, .version = "0.1.0-alpha.6"};
    memset(running.apps, 0x5a, sizeof running.apps);
    svc_update_bind(&update_board);
    updates();
    printf("connections made %u, wakes %u\n", svc_posix_connections(), wakes);

    end_server();
    free(flash);
    if (!test_failures)
        puts("update over the network passes");
    TEST_END();
}
