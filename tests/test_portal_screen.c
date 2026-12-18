/* The live screen: group messages read back by a decoder written here from the contract, runs at
 * their edges, the bound on their size, and the tracker that says which columns changed. */
#include <string.h>

#include "portal/screen.h"
#include "test.h"

enum { ROWS = PORTAL_SCREEN_ROWS, STRIDE = PORTAL_SCREEN_STRIDE, GROUP = PORTAL_SCREEN_GROUP };

/* A group as gfx_stream leaves it, the pixel outside the glass included. */
static uint16_t buffer[GROUP * STRIDE];

/* Pixel i of the message's sequence, in the buffer. */
static uint16_t *at(int i)
{
    return &buffer[i / ROWS * STRIDE + i % ROWS];
}

/* What the browser does with a group message: the pixels, in order, or -1 when it is not one. */
static int decode(const uint8_t *m, size_t size, int *x, int *n, uint16_t *out)
{
    if (size < 4 || m[0] != 1)
        return -1;
    *x = m[1], *n = m[2];
    if (*n < 1 || *n > 16 || *x + *n > 240)
        return -1;
    int total = *n * ROWS, got = 0;
    size_t i = 4;
    if (m[3] == 0) {
        if (size != 4 + (size_t)total * 2)
            return -1;
        for (; got < total; got++, i += 2)
            out[got] = (uint16_t)(m[i] | m[i + 1] << 8);
        return got;
    }
    if (m[3] != 1)
        return -1;
    while (i < size) {
        uint8_t c = m[i++];
        int count = c < 128 ? c + 1 : c - 126;
        int pixels = c < 128 ? count : 1;
        if (i + (size_t)pixels * 2 > size || got + count > total)
            return -1;
        for (int k = 0; k < count; k++) {
            size_t p = c < 128 ? i + 2 * (size_t)k : i;
            out[got++] = (uint16_t)(m[p] | m[p + 1] << 8);
        }
        i += (size_t)pixels * 2;
    }
    return got == total ? got : -1;
}

/* Encodes the buffer as columns x to x + n - 1 and checks what comes back. Returns the size. */
static size_t round_trip(int x, int n)
{
    static uint8_t message[PORTAL_SCREEN_MAX + 64];
    memset(message, 0xee, sizeof message);
    size_t size = portal_screen_group(message, x, n, buffer);
    CHECK(size > 0 && size <= PORTAL_SCREEN_SIZE(n));
    for (size_t i = size; i < sizeof message; i++)
        CHECK(message[i] == 0xee);
    /* Runs only when shorter than the raw pixels. */
    CHECK(message[3] == 1 ? size < PORTAL_SCREEN_SIZE(n) : size == PORTAL_SCREEN_SIZE(n));
    uint16_t pixels[GROUP * ROWS];
    int dx = -1, dn = -1;
    int got = decode(message, size, &dx, &dn, pixels);
    CHECK_EQ(got, n * ROWS);
    CHECK_EQ(dx, x);
    CHECK_EQ(dn, n);
    for (int i = 0; i < got; i++)
        if (pixels[i] != *at(i)) {
            CHECK_EQ(pixels[i], *at(i));
            break;
        }
    return size;
}

/* The pixel outside the glass changes all the time and must never show. */
static void garbage_below(void)
{
    static uint16_t noise = 0x1234;
    for (int c = 0; c < GROUP; c++)
        buffer[c * STRIDE + ROWS] = noise += 0x9e37;
}

static void fill(uint16_t value)
{
    for (int i = 0; i < GROUP * ROWS; i++)
        *at(i) = value;
    garbage_below();
}

static void all_different(void)
{
    for (int i = 0; i < GROUP * ROWS; i++)
        *at(i) = (uint16_t)(i * 7 + 1);
    garbage_below();
}

static size_t format_of(int x, int n)
{
    static uint8_t message[PORTAL_SCREEN_MAX];
    portal_screen_group(message, x, n, buffer);
    return message[3];
}

static void runs(void)
{
    CHECK_EQ(PORTAL_SCREEN_MAX, 4324);
    CHECK_EQ(PORTAL_SCREEN_SIZE(16), 4324);

    /* One colour: one run of 129 after another. 16 columns are 2160 pixels, 17 runs. */
    fill(0xf800);
    CHECK_EQ(round_trip(0, 16), 4 + 17 * 3);
    CHECK_EQ(format_of(0, 16), PORTAL_SCREEN_RUNS);
    CHECK_EQ(round_trip(0, 1), 4 + 2 * 3);
    CHECK_EQ(round_trip(224, 16), 4 + 17 * 3);

    /* All different: raw, the longest there is. */
    all_different();
    CHECK_EQ(round_trip(0, 16), PORTAL_SCREEN_MAX);
    CHECK_EQ(format_of(0, 16), PORTAL_SCREEN_RAW);

    /* Every n from 1 to 16, both ways. */
    for (int n = 1; n <= 16; n++) {
        fill((uint16_t)n);
        CHECK(round_trip(240 - n, n) < PORTAL_SCREEN_SIZE(n));
        all_different();
        CHECK_EQ(round_trip(0, n), PORTAL_SCREEN_SIZE(n));
        CHECK_EQ(round_trip(240 - n, n), PORTAL_SCREEN_SIZE(n));
    }

    /* Runs of 2, 129 and 130 among different pixels, and literals of 128 and 129. */
    static const int lengths[] = {1, 2, 3, 127, 128, 129, 130, 131, 258, 259};
    for (size_t r = 0; r < sizeof lengths / sizeof *lengths; r++) {
        for (int start = 0; start < 140; start += 67) {
            all_different();
            for (int i = start; i < start + lengths[r]; i++)
                *at(i) = 0xabcd;
            round_trip(0, 16);
            round_trip(0, 3);
        }
    }

    /* Exact messages, read byte by byte. */
    static uint8_t m[PORTAL_SCREEN_MAX];
    fill(0);
    for (int i = 0; i < 129; i++)
        *at(i) = 0x1122;
    *at(129) = 0x3344; /* A literal of one between runs. */
    size_t size = portal_screen_group(m, 8, 1, buffer);
    /* 129 of 0x1122, 1 of 0x3344, 5 of 0. */
    static const uint8_t want[] = {1, 8, 1, 1, 255, 0x22, 0x11, 0, 0x44, 0x33, 131, 0, 0};
    CHECK_EQ(size, sizeof want);
    CHECK(!memcmp(m, want, sizeof want));

    /* A run of 130: 129, then one more as a literal that the next pixels join. */
    all_different();
    for (int i = 0; i < 130; i++)
        *at(i) = 0x0707;
    size = portal_screen_group(m, 0, 2, buffer);
    CHECK_EQ(m[3], PORTAL_SCREEN_RUNS);
    CHECK_EQ(m[4], 255);
    CHECK_EQ(m[7], 127); /* 128 literals: the 130th and 127 different ones. */
    CHECK(m[7 + 1 + 256] < 128);
    round_trip(0, 2);

    /* A run of 2 is a run. */
    fill(0x5555);
    *at(0) = *at(1) = 0x1234;
    size = portal_screen_group(m, 0, 1, buffer);
    static const uint8_t two[] = {1, 0, 1, 1, 128, 0x34, 0x12, 255, 0x55, 0x55, 130, 0x55, 0x55};
    CHECK_EQ(size, sizeof two);
    CHECK(!memcmp(m, two, sizeof two));

    /* Among different pixels it saves nothing: 3 bytes for the run and 1 for the literal after
     * it, against 4 as literals. With the control bytes of the literals, a column is then longer
     * than raw, and raw is sent. */
    all_different();
    *at(1) = *at(0);
    CHECK_EQ(round_trip(0, 1), PORTAL_SCREEN_SIZE(1));

    /* Literals of 128 and 129 alone in a column of the same colour. */
    for (int len = 128; len <= 129; len++) {
        fill(0x5555);
        for (int i = 3; i < 3 + len; i++)
            *at(i) = (uint16_t)(i * 3 + 100);
        round_trip(0, 2);
    }

    /* Runs carry on from one column to the next. */
    fill(0);
    for (int i = ROWS - 3; i < ROWS + 3; i++)
        *at(i) = 0x4242;
    size = portal_screen_group(m, 0, 2, buffer);
    CHECK_EQ(size, 4 + 5 * 3); /* 129 + 3 of 0, 6 across the edge, 129 + 3 of 0. */
    round_trip(0, 2);

    /* Runs that would be exactly as long as raw: raw. Pairs that repeat once, and one more pixel
     * on its own in each literal, make 3 bytes per 2 pixels, which is shorter, so check the bound
     * instead: no message is ever longer than PORTAL_SCREEN_SIZE. */
    uint64_t state = 7;
    for (int round = 0; round < 3000; round++) {
        int n = 1 + (int)(state % 16);
        int x = (int)((state >> 8) % (uint64_t)(241 - n));
        int kind = (int)((state >> 16) % 4);
        uint16_t prev = 0;
        for (int i = 0; i < GROUP * ROWS; i++) {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            /* Kinds: noise, short runs, long runs, two colours. */
            int keep = kind == 0 ? 0 : kind == 1 ? state % 3 == 0 : kind == 2 ? state % 50 != 0 : 1;
            prev = keep ? prev : (uint16_t)(state >> 32);
            if (kind == 3)
                prev = state & 0x10000 ? 0xffff : 0;
            *at(i) = prev;
        }
        garbage_below();
        round_trip(x, n);
    }

    /* Out of range. */
    CHECK_EQ(portal_screen_group(m, 0, 0, buffer), 0);
    CHECK_EQ(portal_screen_group(m, 0, 17, buffer), 0);
    CHECK_EQ(portal_screen_group(m, -1, 4, buffer), 0);
    CHECK_EQ(portal_screen_group(m, 233, 8, buffer), 0);
    CHECK(portal_screen_group(m, 232, 8, buffer) > 0);
    CHECK(portal_screen_group(m, 239, 1, buffer) > 0);
}

/* --- The tracker --- */

/* A whole screen as groups of 16 columns, each column STRIDE pixels. */
static uint16_t screen[240 * STRIDE];

static bool changed(portal_tracker_t *t, int x, int n, int *from, int *count)
{
    return portal_tracker_changed(t, x, n, screen + x * STRIDE, from, count);
}

static void tracker(void)
{
    portal_tracker_t t = {0};
    int from, count;
    for (int i = 0; i < 240 * STRIDE; i++)
        screen[i] = (uint16_t)(i * 31);

    /* At first the browser has nothing: everything changed. */
    for (int x = 0; x < 240; x += 16) {
        CHECK(changed(&t, x, 16, &from, &count));
        CHECK_EQ(from, x);
        CHECK_EQ(count, 16);
    }
    /* Then nothing did. */
    for (int x = 0; x < 240; x += 16)
        CHECK(!changed(&t, x, 16, &from, &count));

    /* One pixel in column 37: only its unit of 8, in the group that holds it. */
    screen[37 * STRIDE + 100] ^= 1;
    int reported = 0;
    for (int x = 0; x < 240; x += 16) {
        if (changed(&t, x, 16, &from, &count)) {
            reported++;
            CHECK_EQ(from, 32);
            CHECK_EQ(count, 8);
        }
    }
    CHECK_EQ(reported, 1);

    /* Two units far apart in one group: from the first to the last. */
    screen[48 * STRIDE] ^= 0x8000;
    screen[63 * STRIDE + 134] ^= 0x8000;
    CHECK(changed(&t, 48, 16, &from, &count));
    CHECK_EQ(from, 48);
    CHECK_EQ(count, 16);
    screen[63 * STRIDE + 134] ^= 0x0400;
    CHECK(changed(&t, 48, 16, &from, &count));
    CHECK_EQ(from, 56);
    CHECK_EQ(count, 8);

    /* The pixel outside the glass changes nothing. */
    for (int c = 0; c < 240; c++)
        screen[c * STRIDE + ROWS] ^= 0xffff;
    for (int x = 0; x < 240; x += 16)
        CHECK(!changed(&t, x, 16, &from, &count));

    /* Groups as the screen sends a part: from a multiple of 8, fewer than 16 columns. */
    screen[10 * STRIDE] ^= 1;
    CHECK(changed(&t, 8, 16, &from, &count));
    CHECK_EQ(from, 8);
    CHECK_EQ(count, 8);
    CHECK(!changed(&t, 0, 8, &from, &count));
    CHECK(!changed(&t, 232, 8, &from, &count));

    /* A new viewer, or a dropped group: forgotten columns count as changed once. */
    portal_tracker_forget(&t, 64, 16);
    CHECK(!changed(&t, 48, 16, &from, &count));
    CHECK(changed(&t, 64, 16, &from, &count));
    CHECK_EQ(from, 64);
    CHECK_EQ(count, 16);
    CHECK(!changed(&t, 64, 16, &from, &count));
    portal_tracker_forget(&t, 66, 3);
    CHECK(changed(&t, 64, 16, &from, &count));
    CHECK_EQ(from, 64);
    CHECK_EQ(count, 8);
    portal_tracker_forget(&t, 0, 240);
    for (int x = 0; x < 240; x += 16)
        CHECK(changed(&t, x, 16, &from, &count));
    portal_tracker_forget(&t, -10, 500);
    CHECK(changed(&t, 224, 16, &from, &count));
    CHECK(!changed(&t, 224, 16, &from, &count));

    /* Columns that do not fill a unit always count, and are not remembered. */
    CHECK(changed(&t, 3, 2, &from, &count));
    CHECK_EQ(from, 3);
    CHECK_EQ(count, 2);
    CHECK(changed(&t, 0, 8, &from, &count));
    CHECK(!changed(&t, 0, 8, &from, &count));
    CHECK(changed(&t, 4, 16, &from, &count));
    CHECK_EQ(from, 4);
    CHECK_EQ(count, 16);

    /* The same picture moved by a column is a change, and so is any single bit anywhere. */
    portal_tracker_t u = {0};
    CHECK(changed(&u, 0, 16, &from, &count));
    for (int bit = 0; bit < 16; bit++) {
        for (int c = 0; c < 16; c += 5) {
            for (int r = 0; r < ROWS; r += 33) {
                screen[c * STRIDE + r] ^= (uint16_t)(1u << bit);
                CHECK(changed(&u, 0, 16, &from, &count));
                screen[c * STRIDE + r] ^= (uint16_t)(1u << bit);
                CHECK(changed(&u, 0, 16, &from, &count));
            }
        }
    }
    /* Two pixels swapped. */
    uint16_t keep = screen[5];
    screen[5] = screen[6], screen[6] = keep;
    CHECK(changed(&u, 0, 16, &from, &count));

    /* Out of range says nothing. */
    CHECK(!portal_tracker_changed(&t, 0, 17, screen, &from, &count));
    CHECK(!portal_tracker_changed(&t, 232, 9, screen, &from, &count));
    CHECK(!portal_tracker_changed(&t, -8, 8, screen, &from, &count));

    /* Encoding only what changed, as the device will. */
    portal_tracker_forget(&t, 0, 240);
    for (int x = 0; x < 240; x += 16)
        changed(&t, x, 16, &from, &count);
    screen[100 * STRIDE + 7] ^= 3;
    static uint8_t m[PORTAL_SCREEN_MAX];
    CHECK(changed(&t, 96, 16, &from, &count));
    size_t size = portal_screen_group(m, from, count, screen + from * STRIDE);
    CHECK_EQ(size, PORTAL_SCREEN_SIZE(8));
    CHECK_EQ(m[1], 96);
    CHECK_EQ(m[2], 8);
}

int main(void)
{
    runs();
    tracker();
    TEST_END();
}
