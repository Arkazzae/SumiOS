#include "image.h"
#include "pick.h"
#include "trial.h"
#include "test.h"
#include <string.h>

typedef struct {
    uint32_t offset, value;
    const image_t *pin;
    uint8_t trailer[33];
} bad_t;
#define LOADER_CASES
#include "loader_vectors.h"

static uint32_t data[IMAGE_LIMIT / 4], code[SEGMENT_LIMIT / 4];
static uint8_t first[sizeof primary_bytes], second[sizeof rescue_bytes];
static uint32_t fault, calls;

static int flash(uint32_t address, uint32_t *buffer, int32_t bytes)
{
    ++calls;
    if (address == fault)
        return 1;
    const uint8_t *source = address >= RESCUE ? second : first;
    uint32_t pos = address - (address >= RESCUE ? RESCUE : PRIMARY);
    if (pos > sizeof first || pos % 4 || bytes <= 0 || bytes % 4 ||
        (size_t)bytes > sizeof first - pos) {
        CHECK(false);
        return 1;
    }
    memcpy(buffer, source + pos, bytes);
    return 0;
}

static void trial(const image_t *image, unsigned expected)
{
    calls = 0;
    memset(code, 0xcc, sizeof code);
    CHECK_EQ(choose_image(image, &rescue, flash, NULL, data, code), expected);
    if (expected) {
        const uint8_t *source = expected == PRIMARY ? primary_bytes : rescue_bytes;
        CHECK(!memcmp(data, source + 32, 16));
        CHECK(!memcmp(code, source + 56, 1024));
    }
    CHECK_EQ(code[expected ? 256 : 0], 0xccccccccu);
}

/* Deliberately pin each malformed image so its digest matches at runtime. */
static void reject(const bad_t *bad)
{
    memcpy(first, primary_bytes, sizeof first);
    memcpy(first + bad->offset, &bad->value, bad->offset >= 24 ? 4 : 1);
    /* Update the appended checksum and hash to match the generated fixture. */
    memcpy(first + sizeof first - 33, bad->trailer, 33);
    CHECK(sha256_matches(first, sizeof first, bad->pin->digest));
    trial(bad->pin, RESCUE);
}

static uint8_t payload[96];
static const uint8_t *map(uint32_t offset, uint32_t size)
{
    CHECK_EQ(offset, PRIMARY + IMAGE_LIMIT);
    CHECK_EQ(size, sizeof payload);
    return payload;
}

static unsigned hints, picks;
void loader_menu_hint(uint32_t slot)
{
    CHECK_EQ(slot, PRIMARY);
    ++hints;
}

uint32_t loader_menu_pick(void)
{
    CHECK(hints > picks);
    ++picks;
    return PICK_SETTINGS;
}

static void handoff(void)
{
    /* An older primary, an incomplete tag and a word already in use
     * must all boot without the loader touching that primary's data. */
    CHECK(!hints && !picks);
    memcpy(first, short_tag_bytes, sizeof first);
    CHECK_EQ(choose_image(&short_tag, &rescue, flash, map, data, code), PRIMARY);
    CHECK(!memcmp(data, first + 32, 52));
    memcpy(first, reserved_bytes, sizeof first);
    CHECK_EQ(choose_image(&reserved, &rescue, flash, map, data, code), PRIMARY);
    CHECK(!memcmp(data, first + 32, 56));
    CHECK(!hints && !picks);

    memcpy(first, picker_bytes, sizeof first);
    first[76] ^= 1;
    CHECK_EQ(choose_image(&picker, &rescue, flash, map, data, code), RESCUE);
    CHECK(!hints && !picks);
    first[76] ^= 1;
    payload[0] ^= 1;
    CHECK_EQ(choose_image(&picker, &rescue, flash, map, data, code), RESCUE);
    CHECK(hints == 1 && !picks);
    payload[0] ^= 1;
    CHECK_EQ(choose_image(&picker, &rescue, flash, map, data, code), PRIMARY);
    CHECK(hints == 2 && picks == 1);
    CHECK(!memcmp(data, first + 32, 52));
    CHECK_EQ(data[13], PICK_SETTINGS);
    CHECK(!memcmp(first, picker_bytes, sizeof first));
}

static void mapping(void)
{
    memcpy(first, mapped_bytes, sizeof first);
    for (unsigned i = 0; i < sizeof payload; ++i)
        payload[i] = i;
    CHECK_EQ(choose_image(&mapped, &rescue, flash, map, data, code), PRIMARY);
    CHECK(!memcmp(data, "S3MAP001", 8));
    CHECK_EQ(code[0], 0x3fca3080);
    trial(&mapped, RESCUE); /* No mapper available. */
    for (unsigned i = 0; i < sizeof payload; ++i) {
        payload[i] ^= 1;
        CHECK_EQ(choose_image(&mapped, &rescue, flash, map, data, code), RESCUE);
        payload[i] ^= 1;
    }
    handoff();
    memcpy(second, mapped_bytes, sizeof second);
    CHECK_EQ(choose_image(NULL, &mapped, flash, map, data, code), 0);
}

/* The resident code's data alias, the staging area above it and a margin on both
 * sides, as the one memory that they are on the chip. A write through one target
 * shows in the other. */
enum {
    MARGIN = 4096,
    ALIAS_WORD = MARGIN / 4,
    STAGE_WORD = (MARGIN + RAM_DATA - RAM_ALIAS) / 4,
    SRAM_WORDS = STAGE_WORD + (IMAGE_LIMIT + MARGIN) / 4,
};
static uint32_t sram[SRAM_WORDS], packed[IMAGE_LIMIT / 4];
#define FILL 0xa5c3f00du
#define DATA_SALT 1
#define CODE_SALT 2

static uint32_t word(uint32_t salt, uint32_t i) /* cases.py */
{
    return i * 0x9e3779b1u + salt;
}

static void pack(const case_t *c)
{
    memset(packed, 0, sizeof packed);
    memcpy(packed, primary_bytes, 24);
    packed[6] = c->at;
    packed[7] = c->data;
    uint32_t *to = packed + 8;
    for (uint32_t i = 0; i < c->data / 4; ++i)
        *to++ = word(DATA_SALT, i);
    *to++ = RAM_CODE;
    *to++ = c->code;
    *to++ = c->top;
    *to++ = c->begin;
    *to++ = c->end;
    for (uint32_t i = 3; i < c->code / 4; ++i)
        *to++ = word(CODE_SALT, i);
    memcpy((uint8_t *)packed + c->body, c->trailer, c->pin.size - c->body);
}

static int staged(uint32_t address, uint32_t *buffer, int32_t bytes)
{
    uint32_t pos = address - PRIMARY;
    CHECK(pos <= sizeof packed && (uint32_t)bytes <= sizeof packed - pos);
    memcpy(buffer, (const uint8_t *)packed + pos, (size_t)bytes);
    return 0;
}

static bool load(const image_t *pin)
{
    for (unsigned i = 0; i < SRAM_WORDS; ++i)
        sram[i] = FILL;
    return s3_load_image(pin, PRIMARY, staged, NULL, sram + STAGE_WORD, sram + ALIAS_WORD);
}

/* Every word: the two targets when accepted, else the staged file alone, and
 * the pattern wherever nothing may write. */
static void memory(const case_t *c, bool moved)
{
    uint32_t to = moved ? STAGE_WORD - (RAM_DATA - c->at) / 4 : 0;
    long wrong = -1;
    for (uint32_t i = 0; i < SRAM_WORDS && wrong < 0; ++i) {
        uint32_t want = FILL;
        if (i >= STAGE_WORD && i - STAGE_WORD < c->pin.size / 4)
            want = packed[i - STAGE_WORD];
        if (moved && i >= ALIAS_WORD && i - ALIAS_WORD < c->code / 4) {
            uint32_t n = i - ALIAS_WORD;
            want = n == 0 ? c->top : n == 1 ? c->begin : n == 2 ? c->end : word(CODE_SALT, n);
        }
        if (moved && i >= to && i - to < c->data / 4)
            want = word(DATA_SALT, i - to);
        if (sram[i] != want)
            wrong = i;
    }
    if (wrong >= 0)
        printf("%s: word at 0x%08lx\n", c->name, (unsigned long)(RAM_ALIAS - MARGIN + 4 * wrong));
    CHECK_EQ(wrong, -1);
}

static void places(void)
{
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        const case_t *c = cases + i;
        pack(c);
        bool accepted = load(&c->pin);
        if (accepted != c->ok)
            printf("%s: %s\n", c->name, accepted ? "accepted" : "refused");
        CHECK_EQ(accepted, c->ok);
        memory(c, accepted && c->ok);
    }
    /* Another address, with startup words that agree, after the hash was made:
     * every rule holds, and the hash alone refuses it. */
    CHECK_EQ(cases[1].at, cases[0].at - 64);
    CHECK(cases[0].ok && cases[1].ok && cases[0].pin.size == cases[1].pin.size);
    pack(cases + 1);
    CHECK(!load(&cases[0].pin));
    memory(cases + 1, false);
}

int main(void)
{
    memcpy(first, primary_bytes, sizeof first);
    memcpy(second, rescue_bytes, sizeof second);
    trial(&primary, PRIMARY);
    CHECK_EQ(calls, 2);
    s3_trial_t record = {0};
    CHECK(!s3_unconfirmed(&record, 7, &primary));
    s3_mark_trial(&record, &primary);
    CHECK(!s3_unconfirmed(&record, 1, &primary));
    CHECK(!s3_unconfirmed(&record, 7, &rescue));
    CHECK(!s3_unconfirmed(&record, 21, &primary));
    CHECK(s3_unconfirmed(&record, 3, &primary));
    CHECK(s3_unconfirmed(&record, 7, &primary));
    for (unsigned i = 0; i < 8; ++i) {
        record.digest[i] ^= 1;
        CHECK(!s3_unconfirmed(&record, 7, &primary));
        record.digest[i] ^= 1;
    }
    record.pending = 0;
    CHECK(!s3_unconfirmed(&record, 3, &primary));
    trial(NULL, RESCUE);
    CHECK_EQ(calls, 2);
    second[64] ^= 1;
    trial(NULL, 0);
    second[64] ^= 1;
    fault = PRIMARY + 1024;
    trial(&primary, RESCUE);
    fault = 0;
    for (unsigned i = 0; i < sizeof first; ++i) {
        first[i] ^= 1;
        trial(&primary, RESCUE);
        first[i] ^= 1;
    }
    first[40] ^= 1;
    second[64] ^= 1;
    trial(&primary, 0);
    memcpy(second, rescue_bytes, sizeof second);
    trial(&(image_t){.size = IMAGE_LIMIT + 16}, RESCUE);
    CHECK_EQ(calls, 2);
    trial(&(image_t){.size = 0}, RESCUE);
    CHECK_EQ(calls, 2);
    for (unsigned i = 0; i < sizeof errors / sizeof *errors; ++i)
        reject(errors + i);
    mapping();
    places();
    TEST_END();
}
