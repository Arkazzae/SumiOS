#include "../../../tests/test.h"
#include "../../../components/board/src/key.h"
#include "system/keymap.h"
#include <string.h>

/* Script the line levels at each SCL rising edge, including START and STOP. */
static unsigned drive, stuck, sample, pos, nbits;
static unsigned bits[1024];
static uint32_t tick;

static void low(unsigned mask)
{
    drive |= mask;
}

static void release(unsigned mask)
{
    if (drive & mask & (1u << 9)) {
        CHECK(pos < nbits);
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
#include "../bus.c"
#include "../keys.c"
#include "../layout.c"

static void byte(unsigned value, unsigned ack_bit)
{
    for (unsigned i = 128; i; i >>= 1)
        bits[nbits++] = !!(value & i);
    bits[nbits++] = ack_bit;
}

static void transaction(unsigned reg, unsigned value, bool read)
{
    byte(0x68, 0);
    byte(reg, 0);
    if (read) {
        bits[nbits++] = 1; /* repeated START */
        byte(0x69, 0);
    }
    byte(value, read);
    bits[nbits++] = 1; /* STOP */
}

static void configuration(unsigned cfg)
{
    nbits = 0;
    transaction(0x1d, 127, false);
    transaction(0x1e, 255, false);
    transaction(1, 17, false);
    transaction(0x1d, 127, true);
    transaction(0x1e, 255, true);
    transaction(1, cfg, true);
}

static void blocks(void)
{
    uint8_t input[6] = {0}, output[] = {0xc8, 0x2e, 0x00, 0x2e, 0x80, 0x2e};
    nbits = 0;
    s3_bus_init();
    CHECK(!s3_bus_write(128, 0, output, 1));
    CHECK(!s3_bus_read(0x69, 0, input, 0));
    CHECK(!s3_bus_read(0x69, 0, input, S3_BUS_MAX + 1));
    CHECK(!s3_bus_write(0x69, 0, NULL, 1));
    byte(0xd2, 0);
    byte(0x5e, 0);
    for (unsigned i = 0; i < sizeof output; ++i)
        byte(output[i], 0);
    bits[nbits++] = 1;
    CHECK(s3_bus_write(0x69, 0x5e, output, sizeof output));
    CHECK(pos == nbits && !drive);

    byte(0xd2, 0);
    byte(0x0c, 0);
    bits[nbits++] = 1;
    byte(0xd3, 0);
    for (unsigned i = 0; i < sizeof input; ++i)
        byte(output[i], i + 1 == sizeof input);
    bits[nbits++] = 1;
    CHECK(s3_bus_read(0x69, 0x0c, input, sizeof input));
    CHECK(pos == nbits && !drive && !memcmp(input, output, sizeof input));

    byte(0xd2, 0);
    byte(0x5e, 0);
    byte(output[0], 0);
    byte(output[1], 1); /* Mid-transfer NACK, then STOP. */
    bits[nbits++] = 1;
    CHECK(!s3_bus_write(0x69, 0x5e, output, sizeof output));
    CHECK(pos == nbits && !drive);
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
    bits[nbits++] = 1;
    CHECK(!s3_keys_init());
    CHECK(pos == nbits && drive == 0);
    configuration(0);
    CHECK(!s3_keys_init());
    CHECK(pos == nbits && drive == 0);
    configuration(17);
    for (unsigned i = 0; i < 10; i++)
        transaction(4, 129, true);
    transaction(2, 31, false);
    CHECK(s3_keys_init());
    CHECK(pos == nbits && drive == 0);
    CHECK(!s3_button());
    stuck = G0;
    CHECK(s3_button());
    keymap_t map = {0};
    os_key_t key;
    CHECK(!s3_key_event(&map, 0, &key));
    stuck = INT_N;
    transaction(4, 128 + 67, true);
    transaction(4, 67, true);
    transaction(4, 0, true);
    transaction(2, 31, false);
    CHECK(s3_keys_waiting());
    CHECK(s3_key_event(&map, 1000, &key));
    CHECK_EQ(key.code, S3_KEY_ENTER);
    CHECK_EQ(key.kind, OS_PRESS);
    CHECK(s3_keys_waiting());
    CHECK(s3_key_event(&map, 3000, &key));
    CHECK_EQ(key.code, S3_KEY_ENTER);
    CHECK_EQ(key.kind, OS_RELEASE);
    CHECK(!s3_key_event(&map, 4000, &key));
    CHECK(pos == nbits && drive == 0);
    stuck = 0;
    CHECK(!s3_keys_waiting()); /* A key held down repeats, but nothing waits. */
}

/* Which boot key, if any, survived in the queue before setup. */
static uint16_t found(const uint8_t *events, unsigned n, int status)
{
    stuck = 0;
    configuration(17);
    for (unsigned i = 0; i < n; ++i)
        transaction(4, events[i], true);
    if (n < S3_KEYS_MOST)
        transaction(4, 0, true);
    if (status >= 0)
        transaction(2, (unsigned)status, true);
    transaction(2, 31, false);
    CHECK(s3_keys_init());
    CHECK(pos == nbits && drive == 0);
    return s3_keys_boot();
}

static void queue(void)
{
    enum { DOWN = 128 + 67, UP = 67 };
    static const uint8_t full[S3_KEYS_MOST] = {1, 1, 1, 1, 1, 1, 1, 1, 1, DOWN};
    CHECK(!found(NULL, 0, -1)); /* As many transactions as without the question. */
    CHECK_EQ(found((uint8_t[]){DOWN}, 1, 1), S3_KEY_ENTER);
    CHECK(found(full + 1, S3_KEYS_MOST - 1, 1));
    CHECK(!found((uint8_t[]){DOWN, UP}, 2, -1));
    CHECK(!found((uint8_t[]){DOWN, UP, 128 + 2}, 3, -1));
    CHECK_EQ(found((uint8_t[]){DOWN, UP, 128 + 1}, 3, 1), S3_KEY_ESC);
    CHECK(!found((uint8_t[]){128 + 1, 1}, 2, -1));
    CHECK(!found((uint8_t[]){128 + 1}, 1, 1 | 8));
    CHECK(!found((uint8_t[]){DOWN}, 1, 1 | 8)); /* It ran over. */
    CHECK(!found(full, S3_KEYS_MOST, -1));
}

static int expected(int code, bool typing, unsigned held)
{
    keymap_t map = {.typing = typing, .held = (uint8_t)held};
    key_event_t event;
    os_key_t out;
    if (!key_decode((uint8_t)code, &event) || !keymap_event(&map, event, 0, &out))
        return 0;
    return out.code;
}

static bool fifo(keymap_t *map, int code, os_key_t *out)
{
    setup_pins();
    stuck = INT_N;
    nbits = 0;
    if (code < 0) {
        byte(0x68, 1);
        bits[nbits++] = 1;
    } else {
        transaction(4, code, true);
        if (!code)
            transaction(2, 31, false);
    }
    bool event = s3_key_event(map, 0, out);
    CHECK(pos == nbits && !drive);
    stuck = 0;
    return event;
}

static void held_keys(void)
{
    keymap_t map = {0};
    os_key_t out;
    CHECK(fifo(&map, 128 + 54, &out));
    CHECK_EQ(out.code, OS_KEY_LEFT);
    map.typing = true;
    CHECK(!s3_key_event(&map, 349999, &out));
    CHECK(s3_key_event(&map, 350000, &out));
    CHECK_EQ(out.kind, OS_REPEAT);
    CHECK_EQ(out.code, OS_KEY_LEFT);
    CHECK(s3_key_event(&map, 440000, &out));
    CHECK(fifo(&map, 54, &out));
    CHECK_EQ(out.kind, OS_RELEASE);
    CHECK_EQ(out.code, OS_KEY_LEFT);
    CHECK(!s3_key_event(&map, 900000, &out));
    CHECK(fifo(&map, 128 + 54, &out));
    CHECK_EQ(out.code, ',');
    CHECK(!fifo(&map, -1, &out));
    CHECK(!s3_key_event(&map, 900000, &out));
    /* The line stays low when the chip is gone. One failed read a turn is enough. */
    stuck = INT_N;
    CHECK(!s3_keys_waiting());
    CHECK(!fifo(&map, 0, &out));
    stuck = INT_N;
    CHECK(s3_keys_waiting());
    stuck = 0;
    CHECK(!fifo(&map, 128 + 14, &out)); /* Alt */
    CHECK(fifo(&map, 128 + 13, &out));
    CHECK_EQ(out.code, 0x105);
    CHECK_EQ(out.held, OS_ALT);
    CHECK(!fifo(&map, 14, &out));
    CHECK(fifo(&map, 13, &out));
    CHECK_EQ(out.code, 0x105);
    CHECK_EQ(out.held, 0);
    CHECK_EQ(out.kind, OS_RELEASE);
}

/* Alt and Shift on the keyboard, in the place where the keys go now. */
static bool switches(keymap_t *map)
{
    bool was = map->cyrillic;
    os_key_t out;
    CHECK(!fifo(map, 128 + 14, &out) && !fifo(map, 128 + 7, &out));
    CHECK(!fifo(map, 7, &out) && !fifo(map, 14, &out));
    if (map->cyrillic == was)
        return false;
    s3_layout_keep(map);
    return true;
}

static int letter(keymap_t *map)
{
    os_key_t out;
    CHECK(fifo(map, 128 + 13, &out)); /* A */
    int code = out.code;
    CHECK(fifo(map, 13, &out));
    CHECK_EQ(out.code, code);
    return code;
}

/* Each place has a layout of its own, as runtime.c asks for it. */
static void places(void)
{
    static const char *const apps[] = {
        "calculator", "calendar", "chat",  "clock",     "docker",   "files",  "fishing",  "ftp",   "github",
        "keyboard",   "level",    "mail",  "metronome", "music",    "nami",   "news",     "notes", "paint",
        "qr",       "radio", "reader",    "recorder", "remote", "snake",    "spectrum",
        "ssh",        "synth",    "terminal", "tuner",  "vpn",      "weather",
    };
    uint64_t taken = 0;
    for (unsigned i = 0; i < sizeof apps / sizeof *apps; ++i) {
        unsigned place = s3_layout_app(apps[i]);
        CHECK(place >= S3_PLACE_APPS && place < S3_PLACE_FIELDS);
        CHECK(!(taken >> (place - 1) & 1));
        taken |= (uint64_t)1 << (place - 1);
    }
    CHECK(s3_layout_app("") >= S3_PLACE_APPS && s3_layout_app("a-foreign-one") < S3_PLACE_FIELDS);
    CHECK(s3_layout_second("ru") && !s3_layout_second("pl") && !s3_layout_second("en") && !s3_layout_second(""));

    keymap_t map = {0};
    unsigned notes = s3_layout_app("notes"), chat = s3_layout_app("chat");
    s3_layout_place(&map, S3_PLACE_NONE);
    CHECK(!switches(&map)); /* Nowhere, or in another language. */
    CHECK_EQ(letter(&map), 'a');

    s3_layout_place(&map, notes);
    CHECK_EQ(letter(&map), 'a');
    CHECK(switches(&map));
    CHECK_EQ(letter(&map), u'ф');
    s3_layout_place(&map, notes); /* The next turn. */
    CHECK_EQ(letter(&map), u'ф');
    s3_layout_place(&map, S3_PLACE_NONE);
    CHECK_EQ(letter(&map), 'a');
    s3_layout_place(&map, chat);
    CHECK_EQ(letter(&map), 'a');
    s3_layout_place(&map, S3_PLACE_SEARCH);
    CHECK_EQ(letter(&map), 'a');
    CHECK(switches(&map));

    /* A field starts in Latin each time, also the one after it, and keeps nothing. */
    s3_layout_place(&map, S3_PLACE_FIELDS + 2);
    CHECK_EQ(letter(&map), 'a');
    CHECK(switches(&map));
    CHECK_EQ(letter(&map), u'ф');
    s3_layout_place(&map, S3_PLACE_FIELDS + 1);
    CHECK_EQ(letter(&map), 'a');
    s3_layout_place(&map, S3_PLACE_ACCOUNT + 9);
    CHECK_EQ(letter(&map), 'a');
    s3_layout_place(&map, s3_layout_app("passwords"));
    CHECK_EQ(letter(&map), 'a');
    CHECK(switches(&map));
    CHECK_EQ(letter(&map), u'ф');
    s3_layout_place(&map, S3_PLACE_NONE);
    s3_layout_place(&map, s3_layout_app("passwords"));
    CHECK_EQ(letter(&map), 'a');
    s3_layout_place(&map, S3_PLACE_FIELDS + 2);
    CHECK_EQ(letter(&map), 'a');

    s3_layout_place(&map, notes);
    CHECK_EQ(letter(&map), u'ф');
    s3_layout_place(&map, S3_PLACE_SEARCH);
    CHECK_EQ(letter(&map), u'ф');
    CHECK(switches(&map));
    s3_layout_place(&map, notes);
    CHECK(switches(&map));
    s3_layout_place(&map, S3_PLACE_SEARCH);
    CHECK_EQ(letter(&map), 'a');
    s3_layout_place(&map, notes);
    CHECK_EQ(letter(&map), 'a');
    for (unsigned i = 0; i < sizeof kept; ++i)
        CHECK_EQ(kept[i], 0);
}

int main(void)
{
    CHECK_EQ(s3_clock_mhz(0, 0), 40);
    CHECK_EQ(s3_clock_mhz(0xa8401, 0), 80);
    CHECK_EQ(s3_clock_mhz(0x400, 1), 160);
    CHECK_EQ(s3_clock_mhz(0x400, 6), 240);
    CHECK_EQ(s3_clock_mhz(0x400, 2), 0);
    CHECK_EQ(s3_clock_mhz(0x400, 3), 0);
    CHECK_EQ(s3_clock_mhz(0x800, 0), 0);
    CHECK_EQ(s3_clock_mhz(1, 0), 0);
    check_bus();
    stuck = 0;
    blocks();
    queue();
    held_keys();
    places();
    for (int mode = 0; mode < 2; mode++)
        for (unsigned m = 0; m < 4; m++)
            for (int i = 0; i <= 255; i++) {
                unsigned held = (m & 1 ? OS_FN : 0) | (m & 2 ? OS_SHIFT : 0);
                keymap_t map = {.typing = mode, .held = (uint8_t)held};
                os_key_t out;
                int actual = fifo(&map, i, &out) ? out.code : 0;
                CHECK_EQ(actual, expected(i, mode, held));
            }
    TEST_END();
}
