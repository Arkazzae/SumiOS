/* From the motion sensor's axes to those of os_tilt, in the poses the user would try. */
#include "../components/system/src/axes.h"
#include "test.h"

static void pose(int16_t x, int16_t y, int16_t z, int want_x, int want_y, int want_z)
{
    const int16_t chip[3] = {x, y, z};
    os_tilt_t t = tilt_from_chip(chip);
    CHECK_EQ(t.x, want_x);
    CHECK_EQ(t.y, want_y);
    CHECK_EQ(t.z, want_z);
}

int main(void)
{
    /* Flat on a table, screen up: the chip feels up out of the screen, down is into it. */
    pose(0, 0, MOTION_G, 0, 0, 1000);
    /* Standing on its bottom edge, screen towards you: up is up the screen, down is down it. */
    pose(0, MOTION_G, 0, 0, 1000, 0);
    /* Lying on its left side: up is to the left of the screen, down to the right. */
    pose(-MOTION_G, 0, 0, 1000, 0, 0);
    /* Upside down, and the extremes of the range. */
    pose(0, 0, -MOTION_G, 0, 0, -1000);
    pose(INT16_MAX, INT16_MIN, INT16_MIN, -1999, -2000, -2000);
    TEST_END();
}
