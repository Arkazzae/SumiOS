/* Updates without the device: signed descriptions, update files, what is offered, and the image
 * written to a slot in memory that behaves like flash. The hash and the signature are stand-ins
 * here: what is tested is that each is asked about the right bytes, and that nothing is trusted
 * before they agree. */
#include <stdint.h>
#include <string.h>

#include "system/catalog.h"
#include "test.h"
#include "update/update.h"

enum { SLOT = 64 * 1024, KEY = 3 };
#define BOARD "cardputer-adv"

/* --- The stand-ins --- */

typedef struct {
    uint64_t lanes[4];
    uint8_t flash[SLOT];
    bool erased[SLOT / UPDATE_SECTOR];
    int writes_into_written;               /* Bytes written where flash was not erased. */
    int fail_erase, fail_write, fail_read; /* Fails the call that many calls from now, 0 never. */
    int erases;
} device_t;

static device_t dev;

/* Four lanes of FNV-1a with different starts. Pieces of any size give the same digest. */
static void hash_start(void *context)
{
    device_t *d = context;
    for (int i = 0; i < 4; i++)
        d->lanes[i] = 14695981039346656037u + (uint64_t)i * 0x9e3779b97f4a7c15u;
}

static void hash_add(void *context, const void *data, size_t size)
{
    device_t *d = context;
    const uint8_t *p = data;
    for (size_t k = 0; k < size; k++)
        for (int i = 0; i < 4; i++)
            d->lanes[i] = (d->lanes[i] ^ p[k]) * 1099511628211u;
}

static void hash_end(void *context, uint8_t digest[32])
{
    device_t *d = context;
    for (int i = 0; i < 32; i++)
        digest[i] = (uint8_t)(d->lanes[i / 8] >> (i % 8 * 8));
}

static void digest_of(const void *data, size_t size, uint8_t digest[32])
{
    device_t d;
    hash_start(&d);
    hash_add(&d, data, size);
    hash_end(&d, digest);
}

/* The signature that key `key` makes over a digest. */
static void sign(int key, const uint8_t digest[32], uint8_t rs[64])
{
    for (int i = 0; i < 64; i++)
        rs[i] = (uint8_t)(digest[i % 32] ^ (key * 37 + i));
}

static bool verify(void *context, int key, const uint8_t digest[32], const uint8_t rs[64])
{
    (void)context;
    uint8_t want[64];
    sign(key, digest, want);
    return !memcmp(want, rs, 64);
}

static bool fails(int *countdown)
{
    return *countdown && !--*countdown;
}

static bool erase(void *context, uint32_t at, uint32_t size)
{
    device_t *d = context;
    CHECK(at % UPDATE_SECTOR == 0 && size == UPDATE_SECTOR && at + size <= SLOT);
    if (fails(&d->fail_erase))
        return false;
    memset(d->flash + at, 0xff, size);
    d->erased[at / UPDATE_SECTOR] = true;
    d->erases++;
    return true;
}

/* Flash only clears bits. */
static bool write(void *context, uint32_t at, const void *data, size_t size)
{
    device_t *d = context;
    CHECK(at + size <= SLOT);
    if (fails(&d->fail_write))
        return false;
    for (size_t i = 0; i < size; i++) {
        d->writes_into_written += d->flash[at + i] != 0xff || !d->erased[(at + i) / UPDATE_SECTOR];
        d->flash[at + i] &= ((const uint8_t *)data)[i];
    }
    return true;
}

static bool read(void *context, uint32_t at, void *data, size_t size)
{
    device_t *d = context;
    CHECK(at + size <= SLOT);
    if (fails(&d->fail_read))
        return false;
    memcpy(data, d->flash + at, size);
    return true;
}

static update_io_t io = {&dev,     1u << KEY, verify, hash_start, hash_add,
                         hash_end, SLOT,      erase,  write,      read};

static void fresh_slot(void)
{
    memset(&dev, 0, sizeof dev);
    memset(dev.flash, 0xa5, sizeof dev.flash); /* What an older system left. */
}

/* --- Descriptions and images --- */

enum { IMAGE = 3 * UPDATE_SECTOR + 123 };
static uint8_t image[SLOT + 16];

static void make_image(const char *version, uint32_t size)
{
    uint32_t x = 99;
    for (uint32_t i = 0; i < size; i++)
        image[i] = (uint8_t)((x = x * 1664525u + 1013904223u) >> 24);
    image[0] = 0xe9;
    memcpy(image + 0x20, "\x32\x54\xcd\xab", 4);
    memset(image + 0x30, 0, 32);
    memcpy(image + 0x30, version, strlen(version));
}

static void hex(char *out, const uint8_t *bytes, int n)
{
    for (int i = 0; i < n; i++)
        snprintf(out + 2 * i, 3, "%02x", bytes[i]);
}

/* system.json for the image, with `extra` before the closing brace. */
static size_t describe(char out[UPDATE_TEXT_MAX], const char *version, uint32_t size,
                       const char *extra)
{
    uint8_t digest[32];
    char sha[65];
    digest_of(image, size, digest);
    hex(sha, digest, 32);
    return (size_t)snprintf(out, UPDATE_TEXT_MAX,
                            "{\n  \"format\": 1,\n  \"version\": \"%s\",\n  \"board\": \"" BOARD
                            "\",\n  \"api_min\": 1,\n  \"api_max\": 3,\n  \"size\": %u,\n"
                            "  \"sha256\": \"%s\",\n  \"url\": \"https://github.com/Arkazzae/"
                            "SumiOS/releases/download/v%s/sumios-%s.bin\",\n  \"notes\": "
                            "[\"Faster launcher\", \"Longer battery life\"]%s\n}\n",
                            version, (unsigned)size, sha, version, version, extra);
}

static void signature(uint8_t sig[UPDATE_SIGNATURE], int key, const void *text, size_t size)
{
    uint8_t digest[32];
    digest_of(text, size, digest);
    sig[0] = UPDATE_FORMAT;
    sig[1] = (uint8_t)key;
    sign(key, digest, sig + 2);
}

static update_error_t trust_text(const char *text, update_description_t *d)
{
    uint8_t sig[UPDATE_SIGNATURE];
    signature(sig, KEY, text, strlen(text));
    return update_trust(&io, BOARD, text, strlen(text), sig, sizeof sig, d);
}

static void descriptions(void)
{
    char text[UPDATE_TEXT_MAX + 64];
    uint8_t sig[UPDATE_SIGNATURE];
    update_description_t d;
    make_image("1.4.3", IMAGE);
    size_t n = describe(text, "1.4.3", IMAGE, "");
    signature(sig, KEY, text, n);
    CHECK_EQ(update_trust(&io, BOARD, text, n, sig, sizeof sig, &d), UPDATE_OK);
    CHECK(!strcmp(d.version, "1.4.3") && !strcmp(d.board, BOARD));
    CHECK(d.api_min == 1 && d.api_max == 3 && d.size == IMAGE && d.notes == 2);
    CHECK(!strcmp(d.note[1], "Longer battery life"));
    CHECK(!strncmp(d.url, "https://github.com/", 19));
    uint8_t digest[32];
    digest_of(image, IMAGE, digest);
    CHECK(!memcmp(d.sha256, digest, 32));

    /* The signature comes first: before it agrees, nothing of the text counts. */
    update_io_t none = io;
    none.keys = 0;
    CHECK_EQ(update_trust(&none, BOARD, text, n, sig, sizeof sig, &d), UPDATE_NO_KEYS);
    CHECK_EQ(update_trust(&io, BOARD, text, n, sig, sizeof sig - 1, &d), UPDATE_UNKNOWN_FORMAT);
    sig[0] = 2;
    CHECK_EQ(update_trust(&io, BOARD, text, n, sig, sizeof sig, &d), UPDATE_UNKNOWN_FORMAT);
    signature(sig, KEY + 1, text, n);
    CHECK_EQ(update_trust(&io, BOARD, text, n, sig, sizeof sig, &d), UPDATE_UNKNOWN_KEY);
    signature(sig, 200, text, n);
    CHECK_EQ(update_trust(&io, BOARD, text, n, sig, sizeof sig, &d), UPDATE_UNKNOWN_KEY);
    signature(sig, KEY, text, n);
    for (size_t i = 0; i < n; i++) {
        text[i] ^= 0x20;
        CHECK_EQ(update_trust(&io, BOARD, text, n, sig, sizeof sig, &d), UPDATE_BAD_SIGNATURE);
        text[i] ^= 0x20;
    }
    for (size_t i = 2; i < sizeof sig; i++) {
        sig[i] ^= 1;
        CHECK_EQ(update_trust(&io, BOARD, text, n, sig, sizeof sig, &d), UPDATE_BAD_SIGNATURE);
        sig[i] ^= 1;
    }
    /* Signed, but cut anywhere, it is never a description. */
    for (size_t cut = 0; cut < n - 2; cut++) {
        char part[UPDATE_TEXT_MAX];
        memcpy(part, text, cut);
        part[cut] = 0;
        CHECK_EQ(trust_text(part, &d), UPDATE_BAD_DESCRIPTION);
    }

    CHECK_EQ(update_trust(&io, "cardputer", text, n, sig, sizeof sig, &d), UPDATE_WRONG_BOARD);
    update_io_t small = io;
    small.slot = IMAGE - 1;
    CHECK_EQ(update_trust(&small, BOARD, text, n, sig, sizeof sig, &d), UPDATE_TOO_LARGE);

    /* What a later format may add is left alone, nested or not, before the rest or after it. */
    describe(text, "1.4.3", IMAGE, ", \"later\": {\"notes\": [1, {\"x\": []}]}, \"more\": null");
    CHECK_EQ(trust_text(text, &d), UPDATE_OK);
    CHECK_EQ(trust_text("{\"zzz\":[[{}]],\"format\":1,\"version\":\"1.0.0\",\"board\":\"" BOARD
                        "\",\"api_min\":2,\"api_max\":2,\"size\":80,\"sha256\":\"0000000000000000"
                        "000000000000000000000000000000000000000000000000\",\"url\":\"https://x\"}",
                        &d),
             UPDATE_OK);
    CHECK_EQ(d.notes, 0);
    CHECK_EQ(d.expires, 0u);
}

/* --- Expiry of the lists on the network --- */

static update_error_t fresh(const char *expires, uint32_t built, uint32_t now)
{
    char text[UPDATE_TEXT_MAX], extra[64];
    update_description_t d;
    snprintf(extra, sizeof extra, ", \"expires\": %s", expires);
    describe(text, "1.4.3", IMAGE, *expires ? extra : "");
    update_error_t e = trust_text(text, &d);
    return e ? e : update_fresh(&d, built, now);
}

static void expiry(void)
{
    const uint32_t built = 1797000000; /* 12 December 2026. */
    CHECK_EQ(fresh("1813000000", built, built + 100), UPDATE_OK);
    CHECK_EQ(fresh("1813000000", built, 1813000000), UPDATE_OK);
    CHECK_EQ(fresh("1813000000", built, 1813000001), UPDATE_EXPIRED);
    /* Expired before this system was built: the clock cannot bring it back, nor can its lack. */
    CHECK_EQ(fresh("1796999999", built, 0), UPDATE_EXPIRED);
    CHECK_EQ(fresh("1796999999", built, 1700000000), UPDATE_EXPIRED);
    /* Without a time from the network nothing else can be said. */
    CHECK_EQ(fresh("1813000000", built, 0), UPDATE_NO_TIME);
    /* A list that does not say counts as expired. */
    CHECK_EQ(fresh("", built, built + 100), UPDATE_EXPIRED);
    CHECK_EQ(fresh("", built, 0), UPDATE_EXPIRED);
    /* Past 2038 and up to the end of unsigned 32 bits, and not beyond. */
    CHECK_EQ(fresh("2208988800", built, 2208988000u), UPDATE_OK);
    CHECK_EQ(fresh("4294967295", built, 4294967295u), UPDATE_OK);
    CHECK_EQ(fresh("4294967296", built, 0), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(fresh("-1", built, 0), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(fresh("1.8e9", built, 0), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(fresh("\"1813000000\"", built, 0), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(fresh("1813000000, \"expires\": 1813000000", built, 0), UPDATE_BAD_DESCRIPTION);

    /* The clock counts once it was set from the network and is not behind that or the build. */
    CHECK_EQ(update_now(built + 500, built + 100, built), built + 500);
    CHECK_EQ(update_now(built + 100, built + 100, built), built + 100);
    CHECK_EQ(update_now(built + 500, 0, built), 0u);              /* Never set. */
    CHECK_EQ(update_now(built + 50, built + 100, built), 0u);     /* Behind the last setting. */
    CHECK_EQ(update_now(1200, built - 100, built), 0u);           /* From zero after power. */
    CHECK_EQ(update_now(built - 10, built - 100, built), 0u);     /* Behind the build. */
    CHECK_EQ(update_now(5000000000LL, built, built), UINT32_MAX); /* Past 2106. */
    CHECK_EQ(update_now(2208988800LL, 2208988000LL, built), 2208988800u); /* Past 2038. */
}

/* One key of a good description replaced by another text. */
static update_error_t with(const char *key_value, const char *instead)
{
    char text[UPDATE_TEXT_MAX + 512], *at;
    update_description_t d;
    describe(text, "1.4.3", IMAGE, "");
    if (!(at = strstr(text, key_value)))
        return (update_error_t)-1;
    size_t old = strlen(key_value), now = strlen(instead);
    memmove(at + now, at + old, strlen(at + old) + 1);
    memcpy(at, instead, now);
    return trust_text(text, &d);
}

static void broken_descriptions(void)
{
    make_image("1.4.3", IMAGE);
    CHECK_EQ(with("\"format\": 1", "\"format\": 2"), UPDATE_UNKNOWN_FORMAT);
    CHECK_EQ(with("\"format\": 1", "\"format\": 1.0"), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"format\": 1", "\"format\": \"1\""), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"format\": 1,", ""), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"format\": 1", "\"format\": 1, \"format\": 1"), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"api_max\": 3", "\"api_max\": 0"), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"api_min\": 1", "\"api_min\": -1"), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"size\": 12411", "\"size\": 4294967296"), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"size\": 12411", "\"size\": 79"), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"size\": 12411", "\"size\": 80"), UPDATE_OK);
    CHECK_EQ(with("\"version\": \"1.4.3\"", "\"version\": \"1.4\""), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"version\": \"1.4.3\"", "\"version\": \"1.4.3-beta\""), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"version\": \"1.4.3\"", "\"version\": \"1.4.3-dev.1\""),
             UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"version\": \"1.4.3\"", "\"version\": \"123456.0.0\""), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"version\": \"1.4.3\"", "\"version\": 143"), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"version\": \"1.4.3\"", "\"version\": \"1.4.3-rc.12\""), UPDATE_OK);
    CHECK_EQ(with("\"board\": \"", "\"board\": \"x"), UPDATE_WRONG_BOARD);
    CHECK_EQ(with("\"board\": \"" BOARD "\"", "\"board\": \"\""), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"sha256\": \"", "\"sha256\": \"0"), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"sha256\": \"", "\"sha256\": \"Q"), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("https://", "http://"), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("https://github.com", "https:// github.com"), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"notes\": [", "\"notes\": [\"three\", \"four\", "), UPDATE_OK);
    CHECK_EQ(with("\"notes\": [", "\"notes\": [\"three\", \"four\", \"five\", "),
             UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"notes\": [", "\"notes\": [1, "), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"notes\": [", "\"notes\": [[], "), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"notes\": [", "\"notes\": [\"\", "), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"notes\": [", "\"notes\": [\"a\\nb\", "), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(with("\"notes\": [\"Faster launcher\", \"Longer battery life\"]", "\"notes\": {}"),
             UPDATE_BAD_DESCRIPTION);
    char note[UPDATE_NOTE_MAX + 32];
    for (int n = UPDATE_NOTE_MAX - 1; n <= UPDATE_NOTE_MAX + 1; n++) {
        snprintf(
            note, sizeof note, "\"notes\": [\"%.*s\", ", n,
            "nnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnn");
        CHECK_EQ(with("\"notes\": [", note),
                 n <= UPDATE_NOTE_MAX ? UPDATE_OK : UPDATE_BAD_DESCRIPTION);
    }
    /* A document that is not one object. */
    CHECK_EQ(with("{", "[{"), UPDATE_BAD_DESCRIPTION);
    update_description_t d;
    CHECK_EQ(trust_text("[]", &d), UPDATE_BAD_DESCRIPTION);
    CHECK_EQ(trust_text("{} {}", &d), UPDATE_BAD_DESCRIPTION);
}

static void versions(void)
{
    static const char *const good[] = {"0.1.0",          "1.4.3",
                                       "0.1.0-alpha.1",  "10.20.30-beta.4",
                                       "1.0.0-rc.99999", "99999.99999.99999-alpha.99999"};
    static const char *const bad[] = {"",
                                      "1",
                                      "1.4",
                                      "1.4.3.",
                                      "1.4.3-",
                                      "1.4.3-alpha",
                                      "1.4.3-alpha.",
                                      "1.4.3-gamma.1",
                                      "v1.4.3",
                                      "1.4.3 ",
                                      "1..3",
                                      "100000.0.0",
                                      "1.4.3-alpha.1.2",
                                      "-1.4.3"};
    for (size_t i = 0; i < sizeof good / sizeof *good; i++)
        CHECK(update_version(good[i]));
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        CHECK(!update_version(bad[i]));
}

static update_offer_t offer(const char *version, const char *running, bool card, bool test,
                            const char *failed)
{
    update_description_t d = {0};
    strcpy(d.version, version);
    return update_offer(&d, catalog_compare(version, running), card, test, failed);
}

static void offers(void)
{
    /* From the network: only newer, test versions only when asked for, a failed one apart. */
    CHECK_EQ(offer("1.4.3", "1.4.2", false, false, ""), UPDATE_NEWER);
    CHECK_EQ(offer("1.4.2", "1.4.2", false, true, ""), UPDATE_NONE);
    CHECK_EQ(offer("1.4.1", "1.4.2", false, true, ""), UPDATE_NONE);
    CHECK_EQ(offer("1.5.0-beta.1", "1.4.2", false, false, ""), UPDATE_NONE);
    CHECK_EQ(offer("1.5.0-beta.1", "1.4.2", false, true, ""), UPDATE_NEWER);
    CHECK_EQ(offer("0.1.0-alpha.3", "0.1.0-alpha.2", false, true, ""), UPDATE_NEWER);
    CHECK_EQ(offer("0.1.0", "0.1.0-rc.1", false, false, ""), UPDATE_NEWER);
    CHECK_EQ(offer("0.1.0-rc.1", "0.1.0", false, true, ""), UPDATE_NONE);
    CHECK_EQ(offer("1.4.3", "1.4.2", false, false, "1.4.3"), UPDATE_FAILED);
    CHECK_EQ(offer("1.4.4", "1.4.2", false, false, "1.4.3"), UPDATE_NEWER);
    /* From the card: any newer one that is checked, never an older one. */
    CHECK_EQ(offer("1.4.1", "1.4.2", true, false, ""), UPDATE_NONE);
    CHECK_EQ(offer("0.1.0-rc.1", "0.1.0", true, true, ""), UPDATE_NONE);
    CHECK_EQ(offer("1.4.2", "1.4.2", true, false, ""), UPDATE_NONE);
    CHECK_EQ(offer("1.5.0-beta.1", "1.4.2", true, false, ""), UPDATE_NEWER);
    CHECK_EQ(offer("1.4.3", "1.4.2", true, false, "1.4.3"), UPDATE_FAILED);
}

/* --- Writing --- */

static bool keep_going(void *context, uint32_t checked)
{
    uint32_t *last = context;
    CHECK(checked >= *last && checked % 4096 == 0);
    *last = checked;
    return true;
}

static bool stop_at_8k(void *context, uint32_t checked)
{
    (void)context;
    return checked < 8192;
}

static uint8_t buffer[4096];

/* Writes the image in pieces of `piece` bytes, or random ones for 0, and checks it. */
static update_error_t write_image(const update_description_t *d, const uint8_t *from, uint32_t size,
                                  size_t piece, uint32_t *random)
{
    update_writer_t w;
    update_write_start(&w, &io, d);
    for (uint32_t at = 0; at < size;) {
        size_t n = piece ? piece : 1 + (*random = *random * 69069u + 1) % 5000;
        n = n < size - at ? n : size - at;
        update_error_t e = update_write(&w, from + at, n);
        if (e)
            return e;
        at += (uint32_t)n;
    }
    uint32_t last = 0;
    return update_check(&w, buffer, sizeof buffer, keep_going, &last);
}

static void writing(void)
{
    update_description_t d;
    char text[UPDATE_TEXT_MAX];
    uint32_t random = 1;
    make_image("1.4.3", IMAGE);
    describe(text, "1.4.3", IMAGE, "");
    CHECK_EQ(trust_text(text, &d), UPDATE_OK);

    static const size_t pieces[] = {0, 1, 7, 512, 4096, 4095, 4097, IMAGE};
    for (size_t i = 0; i < sizeof pieces / sizeof *pieces; i++) {
        fresh_slot();
        CHECK_EQ(write_image(&d, image, IMAGE, pieces[i], &random), UPDATE_OK);
        CHECK(!memcmp(dev.flash, image, IMAGE));
        CHECK_EQ(dev.writes_into_written, 0);
        /* Only the sectors of the image are erased. */
        CHECK_EQ(dev.erases, 4);
        CHECK_EQ(dev.flash[4 * UPDATE_SECTOR], 0xa5);
    }

    /* Too long, cut, pieces in the wrong order, another image, another version inside. */
    fresh_slot();
    update_writer_t w;
    update_write_start(&w, &io, &d);
    CHECK_EQ(update_write(&w, image, IMAGE + 1), UPDATE_DAMAGED);
    CHECK_EQ(update_write(&w, image, IMAGE), UPDATE_OK);
    CHECK_EQ(update_write(&w, image, 1), UPDATE_DAMAGED);
    for (uint32_t cut = 0; cut < IMAGE; cut += 777) {
        fresh_slot();
        CHECK_EQ(write_image(&d, image, cut, 0, &random), UPDATE_CUT);
    }
    static uint8_t swapped[IMAGE];
    memcpy(swapped, image, IMAGE);
    memcpy(swapped + 4096, image + 8192, 4096);
    memcpy(swapped + 8192, image + 4096, 4096);
    fresh_slot();
    CHECK_EQ(write_image(&d, swapped, IMAGE, 4096, &random), UPDATE_DAMAGED);
    for (uint32_t i = 0; i < IMAGE; i += 1 + i / 3) {
        swapped[i] = image[i] ^ 0x10;
        fresh_slot();
        CHECK_EQ(write_image(&d, swapped, IMAGE, 0, &random), UPDATE_DAMAGED);
        swapped[i] = image[i];
    }
    make_image("1.4.4", IMAGE);
    fresh_slot();
    update_write_start(&w, &io, &d);
    CHECK_EQ(update_write(&w, image, UPDATE_HEAD - 1), UPDATE_OK);
    CHECK_EQ(update_write(&w, image + UPDATE_HEAD - 1, 1), UPDATE_DAMAGED);
    make_image("1.4.3", IMAGE);
    image[0] = 0xea;
    fresh_slot();
    CHECK_EQ(write_image(&d, image, IMAGE, 0, &random), UPDATE_DAMAGED);
    make_image("1.4.3", IMAGE);
    image[0x21] = 0;
    fresh_slot();
    CHECK_EQ(write_image(&d, image, IMAGE, 0, &random), UPDATE_DAMAGED);

    /* Flash that fails or changes, and a stop while checking. */
    make_image("1.4.3", IMAGE);
    for (int k = 1; k <= 4; k++) {
        fresh_slot();
        dev.fail_erase = k;
        CHECK_EQ(write_image(&d, image, IMAGE, 1000, &random), UPDATE_FLASH);
        fresh_slot();
        dev.fail_write = k;
        CHECK_EQ(write_image(&d, image, IMAGE, 1000, &random), UPDATE_FLASH);
        fresh_slot();
        dev.fail_read = k;
        CHECK_EQ(write_image(&d, image, IMAGE, 1000, &random), UPDATE_FLASH);
    }
    fresh_slot();
    update_write_start(&w, &io, &d);
    CHECK_EQ(update_write(&w, image, IMAGE), UPDATE_OK);
    /* Reading back needs space to make progress. */
    CHECK_EQ(update_check(&w, buffer, 0, keep_going, &(uint32_t){0}), UPDATE_FLASH);
    CHECK_EQ(update_check(&w, NULL, 1, keep_going, &(uint32_t){0}), UPDATE_FLASH);
    CHECK_EQ(update_check(&w, swapped, sizeof swapped, keep_going, &(uint32_t){0}), UPDATE_OK);
    dev.flash[IMAGE - 1] ^= 4;
    uint32_t last = 0;
    CHECK_EQ(update_check(&w, buffer, sizeof buffer, keep_going, &last), UPDATE_DAMAGED);
    CHECK_EQ(last, 3 * 4096);
    dev.flash[IMAGE - 1] ^= 4;
    CHECK_EQ(update_check(&w, buffer, sizeof buffer, stop_at_8k, NULL), UPDATE_STOPPED);
    CHECK_EQ(update_check(&w, buffer, sizeof buffer, keep_going, &(uint32_t){0}), UPDATE_OK);
}

/* --- Update files --- */

static uint8_t file[SLOT + UPDATE_TEXT_MAX + 128];

static size_t make_file(const char *version, uint32_t size, int key, const char *board)
{
    char text[UPDATE_TEXT_MAX];
    make_image(version, size);
    size_t n = describe(text, version, size, "");
    if (board) {
        char *at = strstr(text, BOARD);
        memmove(at + strlen(board), at + strlen(BOARD), strlen(at + strlen(BOARD)) + 1);
        memcpy(at, board, strlen(board));
        n = strlen(text);
    }
    memcpy(file, "SUMIOSUP\1\0\0\0", 12);
    uint32_t sizes[3] = {(uint32_t)n, UPDATE_SIGNATURE, size};
    for (int i = 0; i < 3; i++)
        for (int b = 0; b < 4; b++)
            file[12 + 4 * i + b] = (uint8_t)(sizes[i] >> (8 * b));
    memcpy(file + UPDATE_HEADER, text, n);
    signature(file + UPDATE_HEADER + n, key, text, n);
    memcpy(file + UPDATE_HEADER + n + UPDATE_SIGNATURE, image, size);
    return UPDATE_HEADER + n + UPDATE_SIGNATURE + size;
}

/* Reads the file as the card gives it: offered first, then installed from the same pieces. */
static update_error_t install_file(size_t size, size_t piece, uint32_t *random, bool *offered)
{
    update_file_t f;
    update_file_start(&f, &io, BOARD, false);
    *offered = false;
    for (size_t at = 0; at < size;) {
        size_t n = piece ? piece : 1 + (*random = *random * 69069u + 1) % 6000;
        n = n < size - at ? n : size - at;
        size_t used = update_file_feed(&f, file + at, n);
        if (f.stage == UPDATE_FILE_IMAGE && !f.install) {
            *offered = true;
            f.install = true;
            used += update_file_feed(&f, file + at + used, n - used);
        }
        if (f.stage == UPDATE_FILE_FAILED)
            return f.error;
        CHECK_EQ(used, n);
        at += n;
    }
    return update_file_check(&f, buffer, sizeof buffer, keep_going, &(uint32_t){0});
}

static void files(void)
{
    uint32_t random = 7;
    bool offered;
    size_t size = make_file("1.4.3", IMAGE, KEY, NULL);
    static const size_t pieces[] = {0, 1, 24, 25, 4096, SLOT * 2};
    for (size_t i = 0; i < sizeof pieces / sizeof *pieces; i++) {
        fresh_slot();
        CHECK_EQ(install_file(size, pieces[i], &random, &offered), UPDATE_OK);
        CHECK(offered && !memcmp(dev.flash, image, IMAGE));
    }

    /* Cut anywhere. Nothing is written before the image is reached. */
    for (size_t cut = 0; cut < size; cut += cut < 2048 ? 1 : 1001) {
        fresh_slot();
        update_error_t e = install_file(cut, 0, &random, &offered);
        CHECK(e == UPDATE_CUT || (cut < UPDATE_HEADER + 300 && e == UPDATE_BAD_DESCRIPTION));
        CHECK_EQ(cut >= size - IMAGE, offered);
        if (!offered)
            CHECK_EQ(dev.erases, 0);
    }

    /* Any byte changed is noticed, by the header, the signature or the hash. */
    for (size_t i = 0; i < size; i += i < 2200 ? 1 : 97) {
        file[i] ^= 0x41;
        fresh_slot();
        CHECK(install_file(size, 0, &random, &offered) != UPDATE_OK);
        file[i] ^= 0x41;
    }
    /* Text, signature or image too long or too short for the header. */
    for (int part = 0; part < 3; part++) {
        for (int by = -1; by <= 1; by += 2) {
            uint8_t *length = file + 12 + 4 * part;
            *length = (uint8_t)(*length + by);
            fresh_slot();
            CHECK(install_file(size, 0, &random, &offered) != UPDATE_OK);
            *length = (uint8_t)(*length - by);
        }
    }
    file[12] = 0x01, file[13] = 0x10; /* 4097 bytes of text. */
    fresh_slot();
    CHECK_EQ(install_file(size, 0, &random, &offered), UPDATE_BAD_DESCRIPTION);
    file[9] = 1;
    CHECK_EQ(install_file(size, 0, &random, &offered), UPDATE_UNKNOWN_FORMAT);

    size = make_file("1.4.3", IMAGE, KEY, "cardputer");
    CHECK_EQ(install_file(size, 0, &random, &offered), UPDATE_WRONG_BOARD);
    size = make_file("1.4.3", IMAGE, 1, NULL);
    CHECK_EQ(install_file(size, 0, &random, &offered), UPDATE_UNKNOWN_KEY);
    size = make_file("1.4.3", SLOT + 1, KEY, NULL);
    CHECK_EQ(install_file(size, 0, &random, &offered), UPDATE_TOO_LARGE);
    size = make_file("1.4.3", SLOT, KEY, NULL);
    fresh_slot();
    CHECK_EQ(install_file(size, 0, &random, &offered), UPDATE_OK);
    CHECK_EQ(dev.erases, SLOT / UPDATE_SECTOR);
    /* More after the image. */
    size = make_file("1.4.3", IMAGE, KEY, NULL);
    CHECK(install_file(size + 1, 0, &random, &offered) == UPDATE_DAMAGED);

    /* Random bytes after a good header and random bytes alone. */
    for (int round = 0; round < 2000; round++) {
        size = 1 + (random = random * 69069u + 1) % 3000;
        for (size_t i = 0; i < size; i++)
            file[i] = (uint8_t)((random = random * 69069u + 1) >> 24);
        if (round % 2)
            memcpy(file, "SUMIOSUP\1\0\0\0\x40\0\0\0\x42\0\0\0", 20);
        fresh_slot();
        CHECK(install_file(size, 0, &random, &offered) != UPDATE_OK);
        CHECK_EQ(dev.erases, 0);
    }
}

int main(void)
{
    descriptions();
    broken_descriptions();
    versions();
    offers();
    expiry();
    writing();
    files();
    TEST_END();
}
