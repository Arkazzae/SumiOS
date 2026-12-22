/* The list of official packages on the host and the emulated S3. The host
 * runs it on the NOR model with power cuts; the S3 on its real flash. */
#include <string.h>
#include "update/official.h"
#include "update/verify.h"
#include "vectors.h"

#ifdef __XTENSA__
#include "boot/uart.h"
#include "boot/loader/trial.h"
extern volatile unsigned stack_guard[];
static bool failed;
#define CHECK(c) do { if (!(c)) { emit("!official " #c "\n"); failed = true; return; } } while (0)
#define CHECK_EQ(a, b) CHECK((a) == (b))
#define TEST(f) do { f(); if (failed) return; } while (0)
#else
#include "test.h"
#include "tests/nor.h"
#include "card/files.h"
#define emit(s) ((void)0)
#define TEST(f) f()

/* The area maps to the NOR model past its first sector, which the model
 * keeps for the settings signature. */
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
#endif

#define OFFER(name) \
    s3_official_offer(name##_list, sizeof name##_list, name##_sig, sizeof name##_sig)

static unsigned counted;

static void count(void *context, const official_entry_t *e)
{
    (void)context;
    counted += e->kind == OFFICIAL_APP || e->kind == OFFICIAL_PORTAL;
}

static bool parses(const uint8_t *bytes, unsigned n, unsigned step)
{
    official_parse_t p;
    official_begin(&p, count, NULL);
    for (unsigned at = 0; at < n; at += step)
        official_feed(&p, bytes + at, n - at < step ? n - at : step);
    return official_end(&p);
}

static bool listed(const uint8_t *sha, uint32_t size)
{
    char id[OFFICIAL_ID];
    memset(id, 'x', sizeof id);
    return s3_official(sha, size, id) && !strcmp(id, APP_ID);
}

/* The apps and their windows in the stored list. */
static unsigned entries(void)
{
    counted = 0;
    return s3_official_each(count, NULL) ? counted : 0;
}

static unsigned lines(const uint8_t *list, unsigned size)
{
    unsigned n = 0;
    while (size--)
        n += list[size] == '\n';
    return n - 1;
}

static void grammar(void)
{
    counted = 0;
    CHECK(parses(first_list, sizeof first_list, sizeof first_list));
    CHECK_EQ(counted, lines(first_list, sizeof first_list));
    official_parse_t p;
    official_begin(&p, NULL, NULL);
    CHECK(official_feed(&p, second_list, sizeof second_list) && official_end(&p));
    CHECK_EQ(p.sequence, 6);
    for (unsigned i = 0; i < sizeof malformed / sizeof *malformed; ++i)
        CHECK(!parses(malformed[i].list, malformed[i].n, 1));
    /* A header alone is a list without packages. */
    CHECK(parses((const uint8_t *)"sumios-apps 1 9\n", 16, 3));
    CHECK(!parses((const uint8_t *)"", 0, 1));
    emit("@official-grammar\n");
}

static void signatures(void)
{
    uint8_t list[sizeof second_list], sig[OFFICIAL_SIGNATURE];
    CHECK_EQ(s3_official_offer(second_list, sizeof second_list, foreign_sig, sizeof foreign_sig),
             OFFICIAL_UNSIGNED);
    CHECK_EQ(s3_official_offer(second_list, sizeof second_list, spare_sig, sizeof spare_sig),
             OFFICIAL_UNSIGNED);
    for (unsigned at = 0; at < sizeof list; at += 97) {
        memcpy(list, second_list, sizeof list);
        list[at] ^= 1;
        CHECK_EQ(s3_official_offer(list, sizeof list, second_sig, sizeof second_sig),
                 OFFICIAL_UNSIGNED);
    }
    for (unsigned at = 0; at < sizeof sig; ++at) {
        memcpy(sig, second_sig, sizeof sig);
        sig[at] ^= at == 1 ? 3 : 1;
        CHECK_EQ(s3_official_offer(second_list, sizeof second_list, sig, sizeof sig),
                 OFFICIAL_UNSIGNED);
    }
    CHECK_EQ(s3_official_offer(second_list, sizeof second_list - 1, second_sig, sizeof second_sig),
             OFFICIAL_UNSIGNED);
    CHECK_EQ(s3_official_offer(second_list, sizeof second_list, second_sig, sizeof second_sig - 1),
             OFFICIAL_UNSIGNED);
    CHECK_EQ(s3_official_offer(second_list, 0, second_sig, sizeof second_sig), OFFICIAL_UNSIGNED);
    CHECK_EQ(s3_official_offer(NULL, 0, NULL, 0), OFFICIAL_UNSIGNED);
    /* Each is signed by the test key, so only the grammar refuses it. */
    for (unsigned i = 0; i < sizeof malformed / sizeof *malformed; ++i)
        CHECK_EQ(s3_official_offer(malformed[i].list, malformed[i].n, malformed[i].sig, 66),
                 OFFICIAL_MALFORMED);
    /* And a list of apps is no update list. */
    static s3_update_t check;
    update_description_t d;
    s3_update_begin(&check);
    CHECK(update_trust(&check.io, S3_RELEASE_BOARD, bad_update_list, sizeof bad_update_list,
                       update_sig, sizeof update_sig, &d) != UPDATE_BAD_SIGNATURE);
    CHECK(update_trust(&check.io, S3_RELEASE_BOARD, first_list, sizeof first_list,
                       first_sig, sizeof first_sig, &d) != UPDATE_OK);
    CHECK_EQ(s3_official_sequence(), 0);
    emit("@official-signature\n");
}

static void sequence(void)
{
    CHECK_EQ(s3_official_sequence(), 0);
    CHECK(!listed(app_sha, APP_SIZE) && !s3_official_each(count, NULL));
    CHECK_EQ(OFFER(first), OFFICIAL_OK);
    CHECK_EQ(entries(), lines(first_list, sizeof first_list));
    CHECK_EQ(s3_official_sequence(), 5);
    CHECK(listed(app_sha, APP_SIZE));
    CHECK(!listed(app_sha, APP_SIZE + 1));
    CHECK(!listed(portal_sha, 4096));
    s3_official_forget();
    CHECK_EQ(s3_official_sequence(), 5);
    CHECK(listed(app_sha, APP_SIZE));
    CHECK_EQ(OFFER(first), OFFICIAL_SAME);
    CHECK_EQ(OFFER(conflict), OFFICIAL_CONFLICT);
    CHECK_EQ(OFFER(older), OFFICIAL_OLDER);
    CHECK_EQ(OFFER(second), OFFICIAL_OK);
    CHECK_EQ(OFFER(first), OFFICIAL_OLDER);
    s3_official_forget();
    CHECK_EQ(s3_official_sequence(), 6);
    CHECK(listed(app_sha, APP_SIZE));
    /* A portal entry never lets a package launch. */
    CHECK(!listed(portal_sha, 4096));
    /* The newest list leaves the app out, which revokes it. */
    CHECK_EQ(OFFER(newest), OFFICIAL_OK);
    CHECK(!listed(app_sha, APP_SIZE));
    s3_official_forget();
    CHECK_EQ(s3_official_sequence(), 7);
    CHECK(!listed(app_sha, APP_SIZE));
    CHECK_EQ(OFFER(second), OFFICIAL_OLDER);
    emit("@official-sequence\n");
}

#ifdef __XTENSA__
void probe(void)
{
    for (unsigned i = 0; i < 16; ++i)
        stack_guard[i] = 0xace0face;
    s3_official_forget();
    if (s3_official_sequence() == 7) {
        /* The second start, on the flash the first one left. */
        CHECK(!listed(app_sha, APP_SIZE));
        emit("@official-kept\n");
    } else {
        TEST(grammar);
        TEST(signatures);
        TEST(sequence);
    }
    for (unsigned i = 0; i < 16; ++i)
        CHECK(stack_guard[i] == 0xace0face);
    s3_confirm_boot();
    emit("@official-done\n");
}
#else
static void blank(void)
{
    memset(disk, 0xff, sizeof disk);
    reset_io();
    s3_official_forget();
}

/* Every byte of every list split at every place. */
static void pieces(void)
{
    for (unsigned step = 1; step < 300; step += step < 8 ? 1 : 37)
        CHECK(parses(second_list, sizeof second_list, step));
}

/* A cut at every change of an update, in each phase of that change. */
static void power(void)
{
    static uint8_t before[S3_VOLUME];
    blank();
    CHECK_EQ(OFFER(first), OFFICIAL_OK);
    memcpy(before, disk, sizeof disk);
    reset_io();
    s3_official_forget();
    CHECK_EQ(OFFER(second), OFFICIAL_OK);
    unsigned changes = nor.programs + nor.erases, newer = 0;
    CHECK(changes > 3);
    for (unsigned cut = 1; cut <= changes; ++cut)
        for (unsigned phase = 0; phase < 3; ++phase) {
            memcpy(disk, before, sizeof disk);
            reset_io();
            s3_official_forget();
            nor.fail_change = cut;
            nor.partial = phase;
            official_result_t r = s3_official_offer(second_list, sizeof second_list, second_sig,
                                                    sizeof second_sig);
            CHECK(r == OFFICIAL_FLASH || (r == OFFICIAL_OK && cut == changes && phase == 2));
            reset_io();
            s3_official_forget();
            uint32_t now = s3_official_sequence();
            CHECK(now == 5 || now == 6);
            CHECK(listed(app_sha, APP_SIZE));
            newer += now == 6;
            /* After a restart the update goes through. */
            r = OFFER(second);
            CHECK(r == (now == 6 ? OFFICIAL_SAME : OFFICIAL_OK));
            s3_official_forget();
            CHECK_EQ(s3_official_sequence(), 6);
        }
    /* Only a cut while the commit word was being written can keep it. */
    CHECK(newer <= 2);

    /* Reads that fail never change what is trusted. */
    for (unsigned i = 1; i < 80; ++i) {
        memcpy(disk, before, sizeof disk);
        reset_io();
        s3_official_forget();
        nor.fail_read = i;
        OFFER(second);
        reset_io();
        s3_official_forget();
        uint32_t now = s3_official_sequence();
        CHECK(now == 5 || now == 6);
    }

    /* A write that reads back wrong is never committed. */
    memcpy(disk, before, sizeof disk);
    reset_io();
    s3_official_forget();
    nor.misprogram = true;
    CHECK_EQ(OFFER(second), OFFICIAL_FLASH);
    nor.misprogram = false;
    s3_official_forget();
    CHECK_EQ(s3_official_sequence(), 5);
}

/* A changed byte in the newest copy: the other copy is used after a
 * restart, and a lookup before it finds nothing. */
static void decay(void)
{
    blank();
    CHECK_EQ(OFFER(first), OFFICIAL_OK);
    CHECK_EQ(OFFER(second), OFFICIAL_OK);
    CHECK(listed(app_sha, APP_SIZE));
    uint32_t copy = model(OFFICIAL_AREA + OFFICIAL_COPY + OFFICIAL_LIST);
    disk[copy + 40] ^= 4;
    CHECK(!listed(app_sha, APP_SIZE) && !s3_official_each(count, NULL));
    s3_official_forget();
    CHECK_EQ(s3_official_sequence(), 5);
    CHECK(listed(app_sha, APP_SIZE));
    /* Nothing outside the two copies was touched. */
    for (unsigned i = 0; i < sizeof disk; ++i)
        if (i < model(OFFICIAL_AREA) || i >= model(OFFICIAL_AREA + 2 * OFFICIAL_COPY))
            CHECK_EQ(disk[i], 0xff);
}

/* The card, as the private stream of card/files.c gives it. */
static const uint8_t *card_list, *card_sig;
static uint32_t card_list_n, card_sig_n;
static const uint8_t *streaming;
static uint32_t streaming_n;

bool s3_stream_open(const char *path, uint32_t *size)
{
    streaming = NULL;
    if (!strcmp(path, OFFICIAL_CARD_LIST) && card_list)
        streaming = card_list, streaming_n = card_list_n;
    else if (!strcmp(path, OFFICIAL_CARD_SIGNATURE) && card_sig)
        streaming = card_sig, streaming_n = card_sig_n;
    *size = streaming ? streaming_n : 0;
    return streaming;
}

bool s3_stream_read(uint32_t position, void *data, size_t count)
{
    if (!streaming || position > streaming_n || count > streaming_n - position)
        return false;
    memcpy(data, streaming + position, count);
    return true;
}

void s3_stream_close(void)
{
    streaming = NULL;
}

static void card(void)
{
    static uint8_t work[OFFICIAL_CARD_WORK];
    blank();
    card_list = first_list, card_list_n = sizeof first_list;
    card_sig = NULL;
    CHECK_EQ(s3_official_card(work, sizeof work), OFFICIAL_MISSING);
    card_sig = first_sig, card_sig_n = sizeof first_sig;
    CHECK_EQ(s3_official_card(work, sizeof work - 1), OFFICIAL_MISSING);
    CHECK_EQ(s3_official_card(work, sizeof work), OFFICIAL_OK);
    CHECK_EQ(s3_official_card(work, sizeof work), OFFICIAL_SAME);
    card_list = second_list, card_list_n = sizeof second_list;
    card_sig_n = sizeof first_sig - 1;
    CHECK_EQ(s3_official_card(work, sizeof work), OFFICIAL_UNSIGNED);
    card_sig = second_sig, card_sig_n = sizeof second_sig;
    CHECK_EQ(s3_official_card(work, sizeof work), OFFICIAL_OK);
    CHECK_EQ(s3_official_sequence(), 6);
    card_list = bad_long_list, card_list_n = sizeof bad_long_list;
    card_sig = bad_long_list_sig, card_sig_n = sizeof bad_long_list_sig;
    CHECK_EQ(s3_official_card(work, sizeof work), OFFICIAL_MISSING);
    CHECK_EQ(s3_official_card(NULL, 0), OFFICIAL_MISSING);
    CHECK_EQ(s3_official_sequence(), 6);
}

int main(void)
{
    blank();
    grammar();
    pieces();
    signatures();
    sequence();
    power();
    decay();
    card();
    TEST_END();
}
#endif
