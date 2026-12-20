#include "test.h"
#include "../card/cache.h"
#include <string.h>

static const image_t pin = {1200, {
     0x41ffd387, 0x8c142ea8, 0x988354fa, 0xc6de0b43,
     0xd72e9c56, 0x20016763, 0xa24da34b, 0x253c7e19,
}};
static _Alignas(4) uint8_t bytes[1200], page[OS_APP_PAGE];
static unsigned writes, fail, last;
static bool read_fault, corrupt;

bool cache_read(uint32_t address, void *out, unsigned size)
{
    uint32_t at = address - cache_address(0);
    if (at >= sizeof page || size > sizeof page - at || read_fault ||
        ((at | size | (uintptr_t)out) & 3))
        return false;
    memcpy(out, page + at, size);
    return true;
}

bool cache_program(uint32_t address, const void *input, unsigned size)
{
    uint32_t at = address - cache_address(0);
    if (at >= sizeof page - CACHE_TAG || size > sizeof page - CACHE_TAG - at ||
        size > 256 - at % 256 || ((at | size | (uintptr_t)input) & 3))
        return false;
    const uint8_t *data = input;
    ++writes;
    last = at;
    for (unsigned j = 0; j < size; ++j) {
        if (writes == fail && j == size / 2)
            return false;
        page[at + j] &= data[j];
    }
    if (corrupt)
        page[at + size - 1] = 0;
    return true;
}

static void reset(void)
{
    writes = fail = 0;
    read_fault = corrupt = false;
    memset(page, 0xff, sizeof page);
    uint8_t *tag = page + sizeof page - CACHE_TAG;
    memcpy(tag, "S3CACHE1", 8);
    memcpy(tag + 8, &pin, sizeof pin);
}

int main(void)
{
    for (unsigned i = 0; i < sizeof bytes; ++i)
        bytes[i] = i;
    reset();
    CHECK(cache_store(0, &pin, bytes));
    CHECK(!memcmp(page, bytes, sizeof bytes));
    CHECK_EQ(writes, 6);
    CHECK_EQ(last, 0);
    CHECK(cache_store(0, &pin, bytes));
    CHECK_EQ(writes, 6);
    for (unsigned i = 1; i <= 6; ++i) {
        reset();
        fail = i;
        CHECK(!cache_store(0, &pin, bytes));
        CHECK(memcmp(page, bytes, 4));
        CHECK(cache_store(0, &pin, bytes));
        CHECK(!memcmp(page, bytes, sizeof bytes));
    }
    reset();
    CHECK(!cache_store(S3_APP_COUNT, &pin, bytes));
    bytes[1199] ^= 1;
    CHECK(!cache_store(0, &pin, bytes));
    bytes[1199] ^= 1;
    read_fault = true;
    CHECK(!cache_store(0, &pin, bytes));
    read_fault = false;
    page[40000] = 0;
    CHECK(!cache_store(0, &pin, bytes));
    page[40000] = 255;
    page[sizeof page - 1] ^= 1;
    CHECK(!cache_store(0, &pin, bytes));
    memset(page, 0xff, sizeof page);
    CHECK(!cache_store(0, &pin, bytes));
    CHECK_EQ(writes, 0);
    reset();
    corrupt = true;
    CHECK(!cache_store(0, &pin, bytes));
    CHECK_EQ(page[0], 255);
    TEST_END();
}
