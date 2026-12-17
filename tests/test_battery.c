#include "../components/board/src/lipo.h"
#include "test.h"

int main(void)
{
    CHECK_EQ(lipo_percent(0), 0);
    CHECK_EQ(lipo_percent(3300), 0);
    CHECK_EQ(lipo_percent(3690), 10);
    CHECK_EQ(lipo_percent(3840), 50);
    CHECK_EQ(lipo_percent(4155), 95);
    CHECK_EQ(lipo_percent(4200), 100);
    CHECK_EQ(lipo_percent(5000), 100);
    for (int mv = 3000, before = 0; mv < 4400; mv++) {
        int p = lipo_percent(mv);
        CHECK(p >= before && p <= before + 1);
        before = p;
    }

    /* Jitter of one percent either way never shows. */
    CHECK_EQ(lipo_steady(50, 51), 50);
    CHECK_EQ(lipo_steady(50, 49), 50);
    CHECK_EQ(lipo_steady(50, 52), 52);
    CHECK_EQ(lipo_steady(50, 48), 48);
    TEST_END();
}
