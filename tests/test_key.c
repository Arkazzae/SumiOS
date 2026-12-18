#include "../components/board/src/key.h"
#include "test.h"

int main(void)
{
    /* From the table in docs/hardware.md, section 4.2. */
    static const struct {
        uint8_t code, row, column;
    } known[] = {{1, 0, 0}, {5, 0, 1}, {61, 0, 12}, {65, 0, 13}, {2, 1, 0}, {3, 2, 0}, {57, 2, 11}, {67, 2, 13}, {4, 3, 0}};
    key_event_t e = {0};
    for (unsigned i = 0; i < sizeof known / sizeof *known; i++) {
        CHECK(key_decode(known[i].code, &e) && !e.down);
        CHECK_EQ(e.key, known[i].row * 14 + known[i].column);
        CHECK(key_decode(known[i].code | 128, &e) && e.down);
    }

    /* Every key comes from exactly one code. */
    int seen[KEY_COUNT] = {0}, valid = 0;
    for (int code = 0; code < 128; code++) {
        if (key_decode((uint8_t)code, &e)) {
            CHECK(e.key < KEY_COUNT);
            seen[e.key]++;
            valid++;
        }
    }
    CHECK_EQ(valid, KEY_COUNT);
    for (int k = 0; k < KEY_COUNT; k++)
        CHECK_EQ(seen[k], 1);
    TEST_END();
}
