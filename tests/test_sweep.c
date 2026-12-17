/* Sends pictures at every moment of a frame and looks for a column where the panel changes from the
 * new picture to the old one or back. */
#include <stdbool.h>

#include "../components/board/src/sweep.h"
#include "test.h"

/* The panel as measured, in microseconds. */
static const double FRAME_US = 16812, LINE_US = 16812 / 344.0;

static int reported_line(double t)
{
    int n = (int)((t - (int)(t / FRAME_US) * FRAME_US) / LINE_US); /* 0 is the first line of the pause. */
    return n < 24 ? 1 : n - 24 + 14;
}

/* When column x is refreshed for the k-th time. */
static double refreshed(int x, int k)
{
    return (k + (24 + 40 + x + 0.5) / 344) * FRAME_US;
}

static bool tears(double start, double column_us, int x, int n)
{
    for (int k = -1; k < 3; k++) {
        bool first_is_new = refreshed(x, k) > start;
        for (int i = 1; i < n; i++) {
            if ((refreshed(x + i, k) > start + i * column_us) != first_is_new)
                return true;
        }
    }
    return false;
}

static void check(int x, int n)
{
    for (double t = 0; t < FRAME_US; t += 7.3) {
        double now = t;
        int wait, rounds = 0;
        while ((wait = sweep_wait(reported_line(now), x, n)) && rounds++ < 8)
            now += wait;
        CHECK(rounds <= 3);
        CHECK(now - t < FRAME_US);
        /* Sending begins up to 60 us after the answer, and takes 54.4 to 56 us per column. */
        CHECK(!tears(now, 54.4, x, n));
        CHECK(!tears(now + 60, 56, x, n));
    }
}

static void the_next_refresh_is_found(void)
{
    for (double t = 0; t < FRAME_US; t += 11) {
        for (int x = 0; x < 240; x += 80) {
            double at = t + sweep_next(reported_line(t), x), k = (at - refreshed(x, 0)) / FRAME_US;
            double off = (k - (int)(k + 0.5)) * FRAME_US; /* Late by at most the pause. */
            CHECK(off > -2 * LINE_US && off < 26 * LINE_US);
        }
    }
}

int main(void)
{
    the_next_refresh_is_found();
    static const int widths[] = {8, 16, 64, 120, 232, 240};
    for (int i = 0; i < 6; i++) {
        for (int x = 0; x + widths[i] <= 240; x += 8)
            check(x, widths[i]);
    }

    /* A full frame may start during nine tenths of the time. */
    int now = 0, total = 0;
    for (double t = 0; t < FRAME_US; t += 1, total++)
        now += sweep_wait(reported_line(t), 0, 240) == 0;
    CHECK(now * 10 > total * 8);
    printf("a full frame can start at once %.1f%% of the time\n", 100.0 * now / total);
    TEST_END();
}
