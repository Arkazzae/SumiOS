/* The ring between network and decoder, with the writer and the reader taking turns at random. */
#include <string.h>

#include "player/ring.h"
#include "test.h"

static int exercise(uint8_t *storage, uint32_t capacity)
{
    player_ring_t ring = {.capacity = capacity, .data = storage};
    uint32_t seed = 5, written = 0, read = 0;
    uint8_t buf[PLAYER_RING + 100];
    /* The counters wrap during the test. */
    atomic_store(&ring.in, 0xFFFF0000u);
    atomic_store(&ring.out, 0xFFFF0000u);
    for (int i = 0; i < 40000; i++) {
        seed = seed * 1103515245 + 12345;
        size_t want = (seed >> 16) % (seed & 1 ? 3000 : 40000);
        if (seed & 2) {
            uint8_t *at;
            size_t room = player_ring_room(&ring, &at), n = want < room ? want : room;
            CHECK(room <= capacity - player_ring_used(&ring));
            CHECK(room || player_ring_used(&ring) == capacity);
            CHECK(at >= ring.data && at + room <= ring.data + capacity);
            for (size_t k = 0; k < n; k++)
                at[k] = (uint8_t)(written++ * 13);
            player_ring_wrote(&ring, n);
        } else if (seed & 4 && !(seed & 0x3F8)) {
            player_ring_clear(&ring);
            read = written;
            CHECK_EQ(player_ring_used(&ring), 0);
        } else {
            size_t n = player_ring_read(&ring, buf, want < sizeof buf ? want : sizeof buf);
            for (size_t k = 0; k < n; k++)
                if (buf[k] != (uint8_t)(read++ * 13)) {
                    CHECK(!"out of order");
                    return 1;
                }
        }
        CHECK(player_ring_used(&ring) <= capacity);
        CHECK_EQ(player_ring_used(&ring), written - read);
    }
    CHECK(atomic_load(&ring.in) < 0xFFFF0000u); /* It did wrap. */
    return 0;
}

int main(void)
{
    static uint8_t full[PLAYER_RING], small[PLAYER_RING_SMALL];
    CHECK_EQ(exercise(full, sizeof full), 0);
    CHECK_EQ(exercise(small, sizeof small), 0);
    TEST_END();
}
