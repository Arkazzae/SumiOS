#include <math.h>
#include <stdint.h>

#include "test.h"
#include "ui/spring.h"

#define CLOSE(got, want, eps)                                                                  \
    do {                                                                                       \
        double g_ = (got), w_ = (want);                                                        \
        if (!(fabs(g_ - w_) <= (eps))) {                                                       \
            printf("%s:%d: %s is %.7f, want %.7f\n", __FILE__, __LINE__, #got, g_, w_);       \
            test_failures++;                                                                   \
        }                                                                                      \
    } while (0)

static const double omega = 2 * 3.14159265358979323846 / 0.38, zeta = 0.86;

/* The design's spring from 0 to 1, t seconds after the start. */
static double design(double t)
{
    if (t <= 0)
        return 0;
    double w = omega * sqrt(1 - zeta * zeta);
    return 1 - exp(-zeta * omega * t) * (cos(w * t) + zeta * omega / w * sin(w * t));
}

/* The general case: offset and speed after t seconds, for any start, in double. */
static void exact(double d, double v, double t, double *offset, double *speed)
{
    double a = zeta * omega, w = omega * sqrt(1 - zeta * zeta), e = exp(-a * t);
    *offset = e * (d * cos(w * t) + (v + a * d) / w * sin(w * t));
    *speed = e * (v * cos(w * t) - (a * v + omega * omega * d) / w * sin(w * t));
}

static void follows_the_design(void)
{
    ui_spring_t s;
    ui_spring_rest(&s, 0);
    ui_spring_to(&s, 1, 1000000);
    for (int ms = -50; ms <= 1000; ms += 5) {
        int64_t t = 1000000 + ms * 1000LL;
        double eps = ui_spring_settled(&s, t) ? 1.0 / 2048 : 2e-5;
        CLOSE(ui_spring_at(&s, t), design(ms / 1000.0), eps);
    }
}

/* Redirects keep the position and the speed, so the path has no corner. */
static void redirects_keep_position_and_speed(void)
{
    ui_spring_t s;
    ui_spring_rest(&s, 10);
    ui_spring_to(&s, 3, 0);
    double d = 7, v = 0, target = 3, start = 0;
    static const struct {
        int64_t at;
        float target;
    } steps[] = {{90000, -4}, {140000, 20}, {150000, 20.5f}, {600000, 0}};
    for (size_t i = 0; i < sizeof steps / sizeof *steps; i++) {
        int64_t t = steps[i].at;
        /* Over 10 us the change of acceleration at the redirect adds less than 1e-6. */
        float before = ui_spring_at(&s, t), step = ui_spring_at(&s, t + 10) - before;
        ui_spring_to(&s, steps[i].target, t);
        CLOSE(ui_spring_at(&s, t), before, 1e-5);
        CLOSE(ui_spring_at(&s, t + 10) - ui_spring_at(&s, t), step, 1e-5);

        double offset, speed;
        exact(d, v, (t - start) / 1e6, &offset, &speed);
        CLOSE(before, target + offset, 1e-4);
        d = target + offset - steps[i].target;
        v = speed;
        target = steps[i].target;
        start = (double)t;
    }
    for (int64_t t = 600000; t < 2000000; t += 10000) {
        double offset, speed;
        exact(d, v, (t - start) / 1e6, &offset, &speed);
        CLOSE(ui_spring_at(&s, t), target + offset, ui_spring_settled(&s, t) ? 1.0 / 2048 : 1e-4);
    }
}

static void settles(void)
{
    ui_spring_t s;
    ui_spring_rest(&s, 5);
    CHECK(ui_spring_settled(&s, INT64_MIN));
    CHECK(ui_spring_at(&s, 123) == 5);
    ui_spring_to(&s, 5, 0);
    CHECK(ui_spring_settled(&s, 0));

    ui_spring_to(&s, 6, 0);
    CHECK(!ui_spring_settled(&s, 300000));
    CHECK(ui_spring_settled(&s, 700000));
    int64_t end = 0;
    for (int64_t t = 0; t <= 2000000; t += 1000) {
        if (ui_spring_settled(&s, t)) {
            end = end ? end : t;
            CHECK(ui_spring_at(&s, t) == 6);
        } else {
            CHECK(!end);
        }
    }
    printf("a move of one unit settles after %lld ms\n", (long long)end / 1000);

    /* Just before it settles the spring is already within 1/2048. */
    ui_spring_to(&s, 0, 5000000);
    int64_t t = 5000000;
    while (!ui_spring_settled(&s, t + 1000))
        t += 1000;
    CHECK(fabsf(ui_spring_at(&s, t)) <= 1.0f / 2048);
}

static void extremes_stay_finite(void)
{
    static const int64_t times[] = {INT64_MIN, -1, 0, 1, INT64_MAX - 1, INT64_MAX};
    static const float targets[] = {0, 1e30f, -1e30f, 1e-30f};
    for (size_t a = 0; a < 6; a++) {
        for (size_t b = 0; b < 6; b++) {
            for (size_t k = 0; k < 4; k++) {
                ui_spring_t s;
                ui_spring_rest(&s, -targets[k]);
                ui_spring_to(&s, targets[k], times[a]);
                ui_spring_to(&s, -targets[k], times[b]);
                for (size_t c = 0; c < 6; c++)
                    CHECK(isfinite(ui_spring_at(&s, times[c])));
            }
        }
    }
}

int main(void)
{
    follows_the_design();
    redirects_keep_position_and_speed();
    settles();
    extremes_stay_finite();
    TEST_END();
}
