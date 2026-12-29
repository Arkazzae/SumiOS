/* Records an app for the picture of the device. Built with -DAPP=<its os_app_t> and -DAPP_ID=<its id>.
 *
 *     app FROM_MS FOR_MS < script > frames
 *
 * writes a picture of 240 x 135 in RGB565 every 40 ms to stdout. The script has one line for each
 * thing that happens, in order: "MS down CODE", "MS up CODE", "MS tilt X Y Z" or "MS random SEED". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stage/stage.h"

extern const os_app_t APP;

enum { FRAME = 40, W = 240, H = 135 };

static int64_t start;

static void until(int ms)
{
    while (stage_run(start + ms * 1000LL) < start + ms * 1000LL)
        ;
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    int from = atoi(argv[1]), to = from + atoi(argv[2]), at = 0, a = 0, b = 0, c = 0;
    char what[16] = "";
    stage_id(APP_ID);
    stage_forget();
    stage_card_in(true);
    stage_network(true);
    stage_open(&APP);
    start = stage_now();
    bool more = scanf("%d %15s", &at, what) == 2;
    for (int t = 0; t < to; t += FRAME) {
        while (more && at <= t) {
            if (scanf("%d", &a) != 1)
                return 2;
            if (!strcmp(what, "tilt") && scanf("%d %d", &b, &c) != 2)
                return 2;
            until(at);
            if (!strcmp(what, "down"))
                stage_key((unsigned)a, 0, OS_PRESS);
            else if (!strcmp(what, "up"))
                stage_key((unsigned)a, 0, OS_RELEASE);
            else if (!strcmp(what, "tilt"))
                stage_tilt(&(os_tilt_t){(int16_t)a, (int16_t)b, (int16_t)c});
            else if (!strcmp(what, "random"))
                stage_random((uint32_t)a);
            more = scanf("%d %15s", &at, what) == 2;
        }
        until(t);
        const uint16_t *pixels = stage_pixels();
        if (!pixels) {
            fprintf(stderr, "%s has closed at %d\n", APP_ID, t);
            return 1;
        }
        if (t >= from)
            fwrite(pixels, 2, W * H, stdout);
    }
    stage_close();
    return 0;
}
