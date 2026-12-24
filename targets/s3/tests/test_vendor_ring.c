/* The rings between the two CPUs (vendor/ring.c): alone, and with two threads
 * that run at the same time. */
#include "../vendor/ring.h"
#include "../../../tests/test.h"
#include <pthread.h>
#include <string.h>

static vh_ring_t ring;
static uint8_t data[2048], packet[VH_PACKET];

static void begin(uint32_t size, uint32_t at)
{
    memset(data, 0xee, sizeof data);
    vh_ring_init(&ring, data, size);
    ring.head = ring.tail = at;         /* where a long run would be */
}

static unsigned fill(uint8_t *p, unsigned n, unsigned seed)
{
    for (unsigned i = 0; i < n; ++i)
        p[i] = (uint8_t)(seed + 7 * i);
    return n;
}

static void sizes(void)
{
    uint8_t want[VH_PACKET];
    begin(512, 0);
    CHECK_EQ(vh_pop(&ring, packet), 0);
    CHECK(!vh_push(&ring, want, 0, NULL, 0));
    /* Every size, in two parts of every ratio, across the end of the buffer
     * and of the counters. */
    for (uint32_t from = 0; from < 2; ++from) {
        begin(512, from ? UINT32_MAX - 5000 : 0);
        for (unsigned n = 1; n <= VH_PACKET; ++n) {
            unsigned first = n * 31 % (n + 1);
            fill(want, n, n);
            CHECK(vh_push(&ring, want, first, want + first, n - first));
            memset(packet, 0xaa, sizeof packet);
            CHECK_EQ(vh_pop(&ring, packet), n);
            CHECK(!memcmp(packet, want, n));
            CHECK(n == VH_PACKET || packet[n] == 0xaa);
        }
        for (unsigned i = 0; i < 512; ++i)
            CHECK_EQ(data[i], 0);       /* nothing of them stays behind: keys come this way */
        CHECK_EQ(vh_refused(&ring), 0);
    }
    CHECK(!vh_push(&ring, want, VH_PACKET, want, 1));
    CHECK_EQ(vh_refused(&ring), 1);
}

static void full(void)
{
    uint8_t p[62];
    begin(256, 0);
    for (unsigned i = 0; i < 4; ++i)
        CHECK(vh_push(&ring, p, fill(p, 62, i), NULL, 0));      /* 64 bytes each: the last fits exactly */
    CHECK(!vh_push(&ring, p, 1, NULL, 0));
    CHECK_EQ(vh_refused(&ring), 1);
    CHECK_EQ(vh_pop(&ring, packet), 62);
    CHECK_EQ(packet[0], 0);             /* the refused one has changed nothing */
    CHECK(!vh_push(&ring, p, 62, p, 1));
    CHECK(vh_push(&ring, p, fill(p, 62, 9), NULL, 0));
    for (unsigned i = 1; i < 5; ++i) {
        CHECK_EQ(vh_pop(&ring, packet), 62);
        CHECK_EQ(packet[0], i < 4 ? i : 9);
    }
    CHECK_EQ(vh_pop(&ring, packet), 0);
}

/* A length that nobody pushed must not write behind the caller's buffer. */
static void spoilt(void)
{
    uint8_t p[8] = {0};
    begin(1024, 0);
    CHECK(vh_push(&ring, p, 8, NULL, 0));
    data[1] = 0xff;
    CHECK(vh_pop(&ring, packet) <= VH_PACKET);
}

/* ---- Two threads. The numbers are in order, and each packet belongs together. */

enum { ROUNDS = 200000 };

static void *pushes(void *unused)
{
    (void)unused;
    uint8_t p[VH_PACKET];
    for (uint32_t i = 0; i < ROUNDS;) {
        unsigned n = 4 + i * 13 % 250;
        memcpy(p, &i, 4);
        fill(p + 4, n - 4, i);
        i += vh_push(&ring, p, n / 2, p + n / 2, n - n / 2);
    }
    return NULL;
}

static void threads(void)
{
    pthread_t t;
    begin(512, UINT32_MAX - 100000);
    CHECK(!pthread_create(&t, NULL, pushes, NULL));
    unsigned bad = 0;
    for (uint32_t i = 0; i < ROUNDS;) {
        unsigned n = vh_pop(&ring, packet);
        if (!n)
            continue;
        uint32_t number;
        memcpy(&number, packet, 4);
        bad += number != i || n != 4 + i * 13 % 250;
        for (unsigned k = 4; k < n; ++k)
            bad += packet[k] != (uint8_t)(i + 7 * (k - 4));
        ++i;
    }
    pthread_join(t, NULL);
    CHECK_EQ(bad, 0);
}

int main(void)
{
    sizes();
    full();
    spoilt();
    threads();
    TEST_END();
}
