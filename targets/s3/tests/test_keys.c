#include "../../../tests/test.h"
#include "../../../components/board/src/key.h"
#include "system/keymap.h"

/* Script the line levels at each SCL rising edge, including START and STOP. */
static unsigned drive, stuck, sample, pos, count;
static unsigned bits[1024];
static uint32_t tick;

static void low(unsigned mask)
{
    drive |= mask;
}

static void release(unsigned mask)
{
    if (drive & mask & (1u << 9)) {
        CHECK(pos < count);
        sample = bits[pos++];
    }
    drive &= ~mask;
}

static void setup_pins(void)
{
    drive = 0;
    sample = 1;
    pos = 0;
}

static unsigned inputs(void)
{
    return ~(drive | stuck | (sample ? 0 : 1u << 8));
}

static uint32_t cycles(void)
{
    return tick += 100;
}

#define S3_KEYS_TEST
#include "../keys.c"

static void byte(unsigned value, unsigned ack_bit)
{
    for (unsigned i = 128; i; i >>= 1)
        bits[count++] = !!(value & i);
    bits[count++] = ack_bit;
}

static void transaction(unsigned reg, unsigned value, bool read)
{
    byte(0x68, 0);
    byte(reg, 0);
    if (read) {
        bits[count++] = 1; /* repeated START */
        byte(0x69, 0);
    }
    byte(value, read);
    bits[count++] = 1; /* STOP */
}

static void configuration(unsigned cfg)
{
    count = 0;
    transaction(0x1d, 127, false);
    transaction(0x1e, 255, false);
    transaction(1, 17, false);
    transaction(0x1d, 127, true);
    transaction(0x1e, 255, true);
    transaction(1, cfg, true);
}

static void check_bus(void)
{
    stuck = SCL;
    tick = UINT32_MAX - 900;
    CHECK(!s3_keys_init());
    CHECK(tick < 5000 && drive == 0);
    stuck = SDA;
    CHECK(!s3_keys_init());
    CHECK(drive == 0);
    stuck = 0;
    byte(0x68, 1); /* no ACK */
    bits[count++] = 1;
    CHECK(!s3_keys_init());
    CHECK(pos == count && drive == 0);
    configuration(0);
    CHECK(!s3_keys_init());
    CHECK(pos == count && drive == 0);
    configuration(17);
    for (unsigned i = 0; i < 10; i++)
        transaction(4, 129, true);
    transaction(2, 31, false);
    CHECK(s3_keys_init());
    CHECK(pos == count && drive == 0);
    CHECK(!s3_button());
    stuck = G0;
    CHECK(s3_button());
    CHECK_EQ(s3_key(), 0);
    stuck = INT_N;
    transaction(4, 128 + 67, true);
    transaction(4, 67, true);
    transaction(4, 0, true);
    transaction(2, 31, false);
    CHECK_EQ(s3_key(), S3_KEY_ENTER);
    CHECK_EQ(s3_key(), 0);
    CHECK_EQ(s3_key(), 0);
    CHECK(pos == count && drive == 0);
}

static int expected(int code, bool typing, unsigned held)
{
    keymap_t map = {.typing = typing, .held = (uint8_t)held};
    key_event_t event;
    os_key_t out;
    if (!key_decode((uint8_t)code, &event) || !keymap_event(&map, event, 0, &out))
        return 0;
    switch (out.code) {
    case OS_KEY_UP: return S3_KEY_UP;
    case OS_KEY_DOWN: return S3_KEY_DOWN;
    case OS_KEY_LEFT: return S3_KEY_LEFT;
    case OS_KEY_RIGHT: return S3_KEY_RIGHT;
    default: return out.code;
    }
}

int main(void)
{
    check_bus();
    CHECK_EQ(decode(-1, false), 0);
    for (int mode = 0; mode < 2; mode++)
        for (unsigned m = 0; m < 4; m++)
            for (int i = 0; i <= 255; i++) {
                unsigned held = (m & 1 ? OS_FN : 0) | (m & 2 ? OS_SHIFT : 0);
                decode(3 | (held & OS_FN ? 128 : 0), mode);
                decode(7 | (held & OS_SHIFT ? 128 : 0), mode);
                CHECK_EQ(decode(i, mode), expected(i, mode, held));
            }
    TEST_END();
}
