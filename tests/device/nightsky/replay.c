/* Replay into the app's actual estimator. The arbitrary zero heading here
 * replaces the astronomical sighting, so this measures stationary drift only. */
#include "motion.h"
#include <stdio.h>

int main(void)
{
    tracker_t t = {0};
    unsigned us, first = 0;
    os_tilt_t a;
    int16_t g[3];
    float raw = 0, peak = 0, yaw = 0;
    while (scanf("%u %hd %hd %hd %hd %hd %hd", &us, &a.x, &a.y, &a.z, &g[0], &g[1], &g[2]) == 7) {
        int64_t last = t.last;
        sky_sample(&t, a, g, us);
        if (!t.ready)
            continue;
        if (!first) {
            first = us;
            t.tracking = true;
            t.view = look(0, 0);
            printf("Bias (deg/s) %.4f %.4f %.4f\n", t.bias.x, t.bias.y, t.bias.z);
        } else {
            if (!t.tracking)
                return 1;
            raw += g[2] / 16.4f * (us - last) / 1000000.f;
            yaw = atan2f(t.view.y.x, t.view.y.y) / RAD;
            if (fabsf(yaw) > peak)
                peak = fabsf(yaw);
            if (us - first >= 60000000) {
                printf(
                    "After 60 s, integrated raw Z %.3f deg, filtered yaw %.3f deg, peak %.3f deg\n",
                    raw, yaw, peak);
                return 0;
            }
        }
    }
    fprintf(stderr, "Not enough data after zeroing\n");
    return 1;
}
