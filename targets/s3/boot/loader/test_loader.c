#include "image.h"
#include "test.h"
#include <string.h>

typedef struct {
    uint32_t offset, value;
    const image_t *pin;
    uint8_t trailer[33];
} bad_t;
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
    CHECK_EQ(choose_image(image, &rescue, flash, data, code), expected);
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

int main(void)
{
    memcpy(first, primary_bytes, sizeof first);
    memcpy(second, rescue_bytes, sizeof second);
    trial(&primary, PRIMARY);
    CHECK_EQ(calls, 2);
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
    TEST_END();
}
