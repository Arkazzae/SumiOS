#include "sweep.h"

/* Measured on the device. The counter stands at 1 between two frames, for 24 lines, and then runs from
 * 14 to 333 through the 320 lines of the controller's memory. Our first column is its line 40.
 * Times are in 1/64 us. */
enum {
    FRAME = 16812 * 64,
    LINE = FRAME / 344,
    FIRST_ACTIVE = 14,
    FIRST_COLUMN = FIRST_ACTIVE + 40,
    PAUSE = 24,
    COLUMN = 56 * 64,  /* Sending one column, with the gaps between transfers. */
    MARGIN = 3 * LINE, /* Reading the counter, a late start, an interrupt. */
};

int sweep_wait(int line, int x, int columns)
{
    /* Time since the refresh was at `x`. In the pause it is somewhere between `since` and
     * `since + unsure`. */
    int unsure = 0;
    if (line < FIRST_ACTIVE) {
        line = FIRST_ACTIVE - PAUSE;
        unsure = PAUSE * LINE;
    }
    int since = (line - FIRST_COLUMN - x) * LINE;
    if (since < 0)
        since += FRAME;

    /* Behind the refresh from the first column on, and done before it comes round again. */
    int latest = FRAME - MARGIN - columns * (COLUMN - LINE);
    if (since >= MARGIN && since + unsure <= latest)
        return 0;
    int wait = since < MARGIN ? MARGIN - since : FRAME + MARGIN - since - unsure;
    return wait / 64 + 1;
}
