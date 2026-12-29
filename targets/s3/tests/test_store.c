/* A NOR model with a power cut before, during or after a physical change.
 * The firmware must never need a second writable copy of user data in RAM. */
#include "test.h"
#include "nor.h"
#include "../store.h"
#include "../preferences.h"
#include "board/backlight.h"
#include <string.h>

static _Alignas(4) uint8_t scratch[S3_STORE_SCRATCH];

static bool mount(void)
{
    return s3_store_mount(scratch, sizeof scratch);
}

static void fresh(void)
{
    memset(disk, 0xff, sizeof disk);
    reset_io();
    CHECK(mount());
    CHECK_EQ(s3_storage(), S3_FLASH);
    CHECK_EQ(nor.programs + nor.erases, 0);
}

static void records(void)
{
    fresh();
    const uint32_t preset = 90000;
    CHECK(!s3_save(S3_KEYS, "x", 1));
    CHECK(!s3_save(S3_QR_PLACE, NULL, 1));
    CHECK(!s3_save(S3_QR_FIRST, "x", S3_QR_MAX + 1));
    CHECK(!s3_save(S3_NOTE, "x", S3_NOTE_MAX + 1));
    CHECK(!s3_save(S3_DURATION, "x", 5));
    CHECK_EQ(s3_load(S3_KEYS, NULL, 0), 0);
    CHECK(s3_store_flush());
    CHECK_EQ(nor.programs, 0);
    CHECK(s3_save(S3_QR_PLACE, "draft", 5));
    CHECK(s3_save(S3_DURATION, &preset, 4));
    CHECK(s3_save(S3_QR_FIRST, "saved", 5));
    CHECK(s3_save(S3_NOTE, "hello", 5));
    CHECK(s3_save(S3_NOTE, "hi", 2));
    CHECK(s3_save(S3_QR_FIRST, NULL, 0));
    CHECK_EQ(s3_storage(), S3_PENDING);
    CHECK(s3_store_flush());
    CHECK(mount());
    char out[8] = {0};
    CHECK_EQ(s3_load(S3_NOTE, out, 1), 2);
    CHECK(!strcmp(out, "h"));
    CHECK_EQ(s3_load(S3_QR_FIRST, NULL, 0), 0);
    CHECK_EQ(s3_load(S3_QR_PLACE, out, sizeof out), 5);
    CHECK(!strcmp(out, "draft"));
    uint32_t value = 0;
    CHECK_EQ(s3_load(S3_DURATION, &value, sizeof value), 4);
    CHECK_EQ(value, preset);
    CHECK(s3_save(S3_QR_PLACE, "draft", 5));
    CHECK_EQ(s3_storage(), S3_FLASH);
    unsigned writes = nor.programs;
    CHECK(s3_store_flush());
    CHECK_EQ(nor.programs, writes);
    CHECK_EQ(nor.erases, 0);
}

/* An old volume's numbered keys are the values of the app "qr", in the
 * same place on flash and under no second name. */
static void numbered_keys(void)
{
    fresh();
    CHECK(s3_save(S3_QR_PLACE, "2 7", 4));
    CHECK(s3_save(S3_QR_FIRST + 2, "third", 5));
    CHECK(s3_store_flush());
    CHECK(mount());
    char out[8] = {0};
    CHECK_EQ(s3_app_load("qr", "place", out, sizeof out), 4);
    CHECK(!strcmp(out, "2 7"));
    CHECK_EQ(s3_app_load("qr", "cc", out, sizeof out), 5);
    CHECK(!memcmp(out, "third", 5));
    CHECK_EQ(s3_app_load("level", "place", NULL, 0), 0);

    CHECK(s3_app_save("qr", "ca", "first", 5));
    CHECK(s3_app_save("level", "ca", "other", 5));
    CHECK(s3_store_flush() && mount());
    CHECK_EQ(s3_load(S3_QR_FIRST, out, sizeof out), 5);
    CHECK(!memcmp(out, "first", 5));
    CHECK_EQ(s3_app_load("level", "ca", out, sizeof out), 5);
    CHECK(!memcmp(out, "other", 5));
    CHECK(s3_app_save("qr", "place", NULL, 0));
    CHECK_EQ(s3_load(S3_QR_PLACE, NULL, 0), 0);
    /* A name with no number is kept like any app's. */
    CHECK(s3_app_save("qr", "cq", "new", 3));
    CHECK(s3_store_flush() && mount());
    CHECK_EQ(s3_app_load("qr", "cq", out, sizeof out), 3);
}

static void packages(void)
{
    fresh();
    CHECK(s3_save(S3_NOTE, "A", 1));
    CHECK(s3_store_flush());
    CHECK(!memcmp(disk + S3_SECTOR, "SKV1", 4));
    CHECK(mount());
    CHECK(!s3_app_save(NULL, "zero", "a", 1));
    CHECK(!s3_app_save("level", "", "a", 1));
    CHECK(!s3_app_save("level", "0123456789abcdef", "a", 1));
    CHECK(!s3_app_save("level", "zero", NULL, 1));
    CHECK(!s3_app_save("level", "zero", "a", 1025));
    CHECK(s3_app_save("level", "zero", "calibrate", 9));
    CHECK(s3_app_save("snake", "zero", "B", 1));
    CHECK(s3_app_save("files", "zero", "C", 1));
    CHECK(s3_app_save("level", "zero", "abcd", 4));
    CHECK(s3_save(S3_QR_FIRST, "abc", 3));
    CHECK(s3_store_flush());
    CHECK(!memcmp(disk + S3_SECTOR + S3_PAGE, "SKV2", 4));
    CHECK(mount());
    char out[5] = {0};
    CHECK_EQ(s3_app_load("level", "zero", out, 2), 4);
    CHECK(!strcmp(out, "ab"));
    CHECK_EQ(s3_app_load("snake", "zero", out, 2), 1);
    CHECK_EQ(out[0], 'B');
    CHECK_EQ(s3_app_load("files", "zero", out, 2), 1);
    CHECK_EQ(out[0], 'C');
    CHECK_EQ(s3_app_load("level", "zer", NULL, 0), 0);
    CHECK(s3_app_save("level", "zero", "abcd", 4));
    CHECK_EQ(s3_storage(), S3_FLASH);
    CHECK(s3_app_save("level", "zero", NULL, 0));
    CHECK(s3_app_save("snake", "zero", NULL, 0));
    CHECK(s3_app_save("files", "zero", NULL, 0));
    CHECK(s3_store_flush());
    CHECK(!memcmp(disk + S3_SECTOR + 2 * S3_PAGE, "SKV1", 4));
    CHECK(mount());
    CHECK_EQ(s3_app_load("level", "zero", NULL, 0), 0);
    CHECK_EQ(s3_load(S3_QR_FIRST, out, sizeof out), 3);
    CHECK(!memcmp(out, "abc", 3));
    char large[1024] = {1};
    char name[] = "a";
    while (s3_app_save("big", name, large, sizeof large)) {
        ++name[0];
        CHECK(name[0] < 'z');
    }
    CHECK(name[0] > 'a');
    CHECK_EQ(s3_app_load("big", name, NULL, 0), 0);
    /* Fill the remaining bytes one at a time, then edit all desktop keys. */
    for (size_t size = sizeof large - 1; size; --size)
        if (s3_app_save("big", name, large, size))
            break;
    CHECK(s3_store_free() < 35);
    uint8_t home[S3_HOME_BYTES] = {1, 1, 1, 0, 0, 2};
    CHECK(s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, home, sizeof home));
    s3_preferences_restore();
    CHECK(s3_adjust(PREF_LIGHT, 1));
    CHECK(s3_save(S3_NOTE, large, S3_NOTE_MAX));
    CHECK(s3_save(S3_DURATION, large, 4));
    CHECK(s3_store_flush());
    CHECK(mount());
    CHECK_EQ(s3_app_load("big", "a", NULL, 0), sizeof large);
    uint8_t restored[S3_HOME_BYTES];
    CHECK_EQ(s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, restored, sizeof restored), sizeof restored);
    CHECK(!memcmp(home, restored, sizeof home));
    CHECK_EQ(s3_load(S3_NOTE, NULL, 0), S3_NOTE_MAX);
}

static void display(void)
{
    fresh();
    s3_preferences_restore();
    CHECK_EQ(s3_brightness(), 179);
    CHECK_EQ(s3_off_time(), 60000000);
    CHECK(!strcmp(s3_preferences()->language, "en"));
    CHECK(!s3_adjust(PREF_COUNT, 1));
    CHECK(!s3_adjust(PREF_LIGHT, 2));
    CHECK(s3_adjust(PREF_LANGUAGE, -1) && s3_adjust(PREF_LANGUAGE, -1)); /* Polish. */
    CHECK(s3_adjust(PREF_LIGHT, -1));
    CHECK(s3_adjust(PREF_OFF, -1));
    CHECK_EQ(s3_off_time(), 30000000);
    CHECK(s3_adjust(PREF_OFF, -1));
    CHECK(s3_store_flush());
    CHECK(mount());
    s3_preferences_restore();
    CHECK_EQ(s3_off_time(), INT64_MAX);
    CHECK_EQ(s3_brightness(), 153);
    CHECK(!strcmp(s3_text(TEXT_SETTINGS), "Ustawienia"));
    for (int i = 0; i < 12; ++i)
        CHECK(s3_adjust(PREF_LIGHT, 1));
    CHECK_EQ(s3_brightness(), 255);
    for (int i = 0; i < 12; ++i)
        CHECK(s3_adjust(PREF_LIGHT, -1));
    CHECK_EQ(s3_brightness(), 26);
    CHECK(s3_adjust(PREF_OFF, 1));
    CHECK_EQ(s3_off_time(), 30000000);
    const uint8_t previous[] = {'p', 'l', 0, 3, 0};
    CHECK(s3_app_save("!system", "display", previous, sizeof previous));
    s3_preferences_restore();
    CHECK_EQ(s3_preferences()->volume, 5);
    CHECK_EQ(s3_preferences()->brightness, 3);
    CHECK_EQ(s3_off_time(), 30000000);
    for (int i = 0; i < 12; ++i)
        CHECK(s3_adjust(PREF_VOLUME, 1));
    CHECK_EQ(s3_preferences()->volume, 10);
    for (int i = 0; i < 12; ++i)
        CHECK(s3_adjust(PREF_VOLUME, -1));
    CHECK(s3_store_flush());
    CHECK(mount());
    s3_preferences_restore();
    CHECK_EQ(s3_preferences()->volume, 0);
    CHECK_EQ(s3_preferences()->city, 0);
    CHECK(s3_set_city(7));
    CHECK(!s3_set_city(255));
    CHECK(s3_store_flush());
    CHECK(mount());
    s3_preferences_restore();
    CHECK_EQ(s3_preferences()->city, 7);
    /* A valid CRC cannot make an unknown code or out-of-range level valid. */
    const uint8_t bad[] = {'p', 'l', 'x', 0, 5, 11, 255};
    CHECK(!s3_preferences_apply((s3_preferences_t){"xx", 1, 1, 1, 0}));
    CHECK(!s3_preferences_apply((s3_preferences_t){"pl", 1, 5, 1, 0}));
    CHECK(!s3_preferences_apply((s3_preferences_t){"pl", 1, 1, 11, 0}));
    CHECK(!s3_preferences_apply((s3_preferences_t){"pl", 0, 1, 1, 0}));
    CHECK(!s3_preferences_apply((s3_preferences_t){"pl", 1, 1, 1, 255}));
    CHECK_EQ(s3_preferences()->city, 7);
    CHECK(s3_app_save("!system", "display", bad, sizeof bad));
    CHECK(s3_store_flush());
    CHECK(mount());
    s3_preferences_restore();
    CHECK_EQ(s3_brightness(), 179);
    CHECK_EQ(s3_off_time(), 60000000);
    CHECK(!strcmp(s3_text(TEXT_SETTINGS), "Settings"));
    CHECK_EQ(s3_preferences()->volume, 5);
    CHECK_EQ(backlight_duty(0), 0);
    CHECK_EQ(backlight_duty(255), 512);
    for (unsigned i = 1; i < 256; ++i) {
        CHECK(backlight_duty(i) >= BACKLIGHT_LOWEST);
        CHECK(backlight_duty(i) > backlight_duty(i - 1));
    }
}

static void refuse_unknown(void)
{
    fresh();
    CHECK(!s3_store_mount(NULL, sizeof scratch));
    CHECK(!s3_store_mount(scratch + 1, sizeof scratch));
    CHECK(!s3_store_mount(scratch, sizeof scratch - 1));
    disk[15] = 0xfe;
    CHECK(!mount());
    disk[15] = 0xff;
    for (unsigned i = 0; i < S3_VOLUME; i += S3_SECTOR) {
        disk[i] = 0;
        CHECK(!mount());
        CHECK_EQ(s3_storage(), S3_FAILED);
        CHECK(s3_save(S3_NOTE, "ram", 3));
        CHECK(!s3_store_flush());
        CHECK_EQ(nor.programs + nor.erases, 0);
        disk[i] = 0xff;
    }
    /* A failure in the last sector must also discard a candidate already
     * found in the first bank, including its variable-length tail. */
    CHECK(mount());
    CHECK(s3_save(S3_NOTE, "A", 1));
    CHECK(s3_app_save("files", "key", "B", 1));
    CHECK(s3_store_flush());
    for (unsigned i = 1; i <= S3_VOLUME / S3_SECTOR; ++i) {
        reset_io();
        nor.fail_read = i;
        CHECK(!mount());
        CHECK_EQ(s3_storage(), S3_FAILED);
        CHECK_EQ(s3_load(S3_NOTE, NULL, 0), 0);
        CHECK_EQ(s3_app_load("files", "key", NULL, 0), 0);
        CHECK(!s3_store_flush());
        CHECK_EQ(nor.programs + nor.erases, 0);
    }
    reset_io();
    CHECK(mount());
    CHECK_EQ(s3_load(S3_NOTE, NULL, 0), 1);
    CHECK_EQ(s3_app_load("files", "key", NULL, 0), 1);
}

static void first_commit(void)
{
    for (unsigned cut = 1; cut <= 3; ++cut) {
        fresh();
        nor.fail_change = cut;
        nor.partial = 1;
        CHECK(s3_save(S3_NOTE, "A", 1));
        CHECK(!s3_store_flush());
        CHECK_EQ(s3_storage(), S3_FAILED);
        reset_io();
        CHECK(mount());
        CHECK_EQ(s3_load(S3_NOTE, NULL, 0), 0);
        CHECK(s3_save(S3_NOTE, "B", 1));
        CHECK(s3_store_flush());
        CHECK(mount());
        char ch;
        CHECK_EQ(s3_load(S3_NOTE, &ch, 1), 1);
        CHECK_EQ(ch, 'B');
    }
}

/* Fill every key, spanning all three sectors of a bank. */
static void full(unsigned generation, bool write)
{
    for (unsigned key = 0; key < S3_KEYS; ++key) {
        unsigned size = key == S3_NOTE ? S3_NOTE_MAX : key == S3_DURATION ? 4 : S3_QR_MAX;
        uint8_t value[S3_QR_MAX], actual[S3_QR_MAX];
        memset(value, generation + key, size);
        if (write)
            CHECK(s3_save(key, value, size));
        else {
            CHECK_EQ(s3_load(key, actual, sizeof actual), size);
            CHECK(!memcmp(value, actual, size));
        }
    }
}

static void rollover(void)
{
    fresh();
    for (unsigned generation = 1; generation <= 5; ++generation) {
        full(generation, true);
        CHECK(s3_store_flush());
        CHECK(mount());
        full(generation, false);
    }
    CHECK_EQ(nor.erases, 0);
    static uint8_t original[S3_VOLUME];
    memcpy(original, disk, sizeof disk);
    reset_io();
    full(6, true);
    CHECK(s3_store_flush());
    CHECK_EQ(nor.erases, 3);
    unsigned changes = nor.programs + nor.erases;
    CHECK(changes > 40);
    /* A completed header may be durable even if the driver returned an
     * error. Every earlier failure must leave generation five intact. */
    for (unsigned cut = 1; cut <= changes; ++cut) {
        for (unsigned phase = 0; phase < 3; ++phase) {
            memcpy(disk, original, sizeof disk);
            reset_io();
            CHECK(mount());
            full(6, true);
            nor.fail_change = cut;
            nor.partial = phase;
            CHECK(!s3_store_flush());
            CHECK_EQ(nor.programs + nor.erases, cut);
            CHECK(!s3_store_flush());
            CHECK_EQ(nor.programs + nor.erases, cut);
            full(6, false); /* still usable in RAM */
            reset_io();
            CHECK(mount());
            full(cut == changes && phase == 2 ? 6 : 5, false);
            full(7, true);
            CHECK(s3_store_flush());
            CHECK(mount());
            full(7, false);
        }
    }
}

static void damage(void)
{
    fresh();
    for (unsigned i = 1; i <= 250; ++i) {
        CHECK(s3_save(S3_DURATION, &i, 4));
        CHECK(s3_store_flush());
    }
    CHECK_EQ(nor.erases, 3);
    CHECK(mount());
    unsigned last = S3_SECTOR + 9 * S3_PAGE;
    /* A corrupt record earlier in the bank cannot hide generation 250. */
    disk[S3_SECTOR + 8] ^= 0x80;
    CHECK(mount());
    uint32_t newest = 0;
    CHECK_EQ(s3_load(S3_DURATION, &newest, 4), 4);
    CHECK_EQ(newest, 250);
    disk[S3_SECTOR + 8] ^= 0x80;
    for (unsigned i = 0; i < 58; ++i) {
        disk[last + i] ^= 1;
        CHECK(mount());
        uint32_t value = 0;
        CHECK_EQ(s3_load(S3_DURATION, &value, 4), 4);
        CHECK_EQ(value, 249);
        disk[last + i] ^= 1;
    }
    CHECK(mount());
    nor.misprogram = true;
    CHECK(s3_save(S3_NOTE, "X", 1));
    CHECK(!s3_store_flush());
    reset_io();
    CHECK(mount());
    CHECK_EQ(s3_load(S3_NOTE, NULL, 0), 0);
    CHECK(s3_save(S3_NOTE, "Y", 1));
    nor.fail_read = nor.reads + 1;
    CHECK(!s3_store_flush());
    reset_io();
    CHECK(mount());
    CHECK_EQ(s3_load(S3_NOTE, NULL, 0), 0);
    uint32_t value = 0;
    CHECK_EQ(s3_load(S3_DURATION, &value, 4), 4);
    CHECK_EQ(value, 250);
}

static bool empty(void)
{
    for (unsigned key = 0; key < S3_KEYS; ++key)
        if (s3_load(key, NULL, 0))
            return false;
    return !s3_app_load("mail", "token", NULL, 0) && !s3_app_load(S3_SYSTEM_ID, "erase", NULL, 0) &&
           !s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, NULL, 0) &&
           s3_app_load(S3_SYSTEM_ID, S3_FRESH_KEY, NULL, 0) == 1;
}

/* The request and the snapshot after it, one page each, are all that is
 * left in flash. */
static bool clean(void)
{
    unsigned pages = 0;
    for (unsigned at = S3_SECTOR; at < S3_VOLUME; at += S3_PAGE) {
        unsigned i = 0;
        while (i < S3_PAGE && disk[at + i] == 0xff)
            ++i;
        pages += i != S3_PAGE;
    }
    return pages == 2 && !memcmp(disk, "SumiOS S3 KV 01", 16);
}

static bool before(void)
{
    char token[7];
    return s3_load(S3_NOTE, NULL, 0) == S3_NOTE_MAX && s3_load(S3_QR_PLACE, NULL, 0) == S3_QR_MAX &&
           s3_app_load("mail", "token", token, sizeof token) == 6 && !memcmp(token, "secret", 6) &&
           s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, NULL, 0) == S3_HOME_BYTES;
}

static bool usable(void)
{
    return s3_save(S3_NOTE, "new", 3) && s3_store_flush() && mount() &&
           s3_load(S3_NOTE, NULL, 0) == 3 && !s3_load(S3_QR_PLACE, NULL, 0);
}

static void erase(void)
{
    /* Nothing to erase, then a volume that belongs to somebody else. */
    fresh();
    CHECK(s3_store_erase());
    CHECK(empty() && clean());
    CHECK(usable());
    fresh();
    disk[S3_SECTOR] = 0;
    CHECK(!mount());
    reset_io();
    CHECK(!s3_store_erase());
    CHECK_EQ(nor.programs + nor.erases, 0);

    /* Every bank holds a snapshot, older ones under the newest. */
    static uint8_t original[S3_VOLUME], halfway[S3_VOLUME];
    fresh();
    const uint8_t home[S3_HOME_BYTES] = {1, 1, 1, 0, 0, 2};
    CHECK(s3_app_save("mail", "token", "secret", 6));
    CHECK(s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, home, sizeof home));
    for (unsigned generation = 1; generation <= 7; ++generation) {
        full(generation, true);
        CHECK(s3_store_flush());
    }
    memcpy(original, disk, sizeof disk);
    CHECK(mount() && before());
    reset_io();
    CHECK(s3_save(S3_DURATION, "abcd", 4)); /* An edit still waiting goes too. */
    CHECK(s3_store_erase());
    CHECK_EQ(s3_storage(), S3_FLASH);
    CHECK(empty() && clean());
    unsigned changes = nor.programs + nor.erases;
    CHECK_EQ(nor.erases, 3 + 4 * 3);
    CHECK(usable());

    unsigned kept = 0, finished = 0;
    for (unsigned cut = 1; cut <= changes; ++cut) {
        for (unsigned phase = 0; phase < 3; ++phase) {
            memcpy(disk, original, sizeof disk);
            reset_io();
            CHECK(mount());
            nor.fail_change = cut;
            nor.partial = phase;
            CHECK(!s3_store_erase());
            CHECK_EQ(s3_storage(), S3_FAILED);
            CHECK_EQ(nor.programs + nor.erases, cut);
            memcpy(halfway, disk, sizeof disk);
            reset_io();
            CHECK(mount());
            if (before()) {
                full(7, false);
                ++kept;
                CHECK(!finished);
                continue;
            }
            ++finished;
            CHECK(empty());
            /* The last two writes are the new snapshot's. A torn one stays
             * as a third page, with nothing but the wish for a first start. */
            CHECK(clean() || cut + 2 > changes);
            unsigned again = nor.programs + nor.erases;
            CHECK(usable());
            /* The power goes a second time while the next start finishes. */
            for (unsigned second = 1; second <= again; ++second) {
                memcpy(disk, halfway, sizeof disk);
                reset_io();
                nor.fail_change = second;
                nor.partial = phase;
                CHECK(!mount());
                CHECK(empty());
                reset_io();
                CHECK(mount());
                CHECK(empty());
                CHECK(usable());
            }
        }
    }
    CHECK(kept && finished > 3 * 12);
}

int main(void)
{
    records();
    packages();
    numbered_keys();
    display();
    refuse_unknown();
    first_commit();
    rollover();
    damage();
    erase();
    TEST_END();
}
