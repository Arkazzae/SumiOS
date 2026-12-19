#include "esp_cpu.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gfx/surface.h"
#include "player/resample.h"
#include <stdio.h>
#include <string.h>
#if !CONFIG_APP_BUILD_TYPE_PURE_RAM_APP
#error "RAM only"
#endif

void original_clear(gfx_surface_t *, uint16_t);
size_t original_resample(player_rate_t *, const int16_t *, size_t, int16_t *, size_t, size_t *);
enum { RUNS = 11, CAP = 240 * 136 + 32 };
static _Alignas(16) uint16_t pixels[2][CAP];
static _Alignas(16) int16_t input[1200], output[2][1200];
static uint32_t seed = 123;
static uint16_t rnd(void)
{
    seed = 1664525u * seed + 1013904223u;
    return seed >> 16;
}

typedef struct {
    int white, w, h, x, y, n, r, offset;
} view;
static gfx_surface_t surface(int side, view v)
{
    gfx_surface_t s;
    gfx_surface_init(&s, (uint8_t *)(pixels[side] + 8) + v.offset, v.w, v.h,
                     v.white ? GFX_WHITE4 : GFX_RGB565);
    gfx_surface_clip(&s, &(gfx_rect_t){v.x, v.y, v.n, v.r});
    gfx_surface_clean(&s);
    return s;
}

static int verify_view(view v)
{
    gfx_surface_t a = surface(0, v), b = surface(1, v);
    unsigned count = (a.stride * a.h + v.offset + 1) / 2 + 16;
    if (count > CAP)
        return 0;
    for (unsigned i = 0; i < count; i++)
        pixels[0][i] = pixels[1][i] = rnd();
    uint16_t color = rnd();
    original_clear(&a, color);
    gfx_clear(&b, color);
    if (a.dirty_x0 != b.dirty_x0 || a.dirty_x1 != b.dirty_x1)
        return 0;
    for (unsigned i = 0; i < count; i++)
        if (pixels[0][i] != pixels[1][i]) {
            printf("core: FAIL pixel white=%d w=%d off=%d i=%u %x %x\n", v.white, v.w, v.offset, i,
                   pixels[0][i], pixels[1][i]);
            return 0;
        }
    return 1;
}

static int verify_rate(unsigned hz, int off)
{
    player_rate_t a, b;
    player_rate_start(&a, hz);
    b = a;
    for (int j = 0; j < 90; j++) {
        size_t used[2], made[2], count = rnd() % 80, room = rnd() % 100;
        if (!j)
            room = 0;
        if (j == 1)
            count = 0;
        int pos = 8 + (j & 7);
        memset(output, 0x55, sizeof output);
        used[0] = original_resample(&a, input + off, count, output[0] + pos, room, &made[0]);
        used[1] = player_resample(&b, input + off, count, output[1] + pos, room, &made[1]);
        if (used[0] != used[1] || made[0] != made[1] || memcmp(&a, &b, sizeof a) ||
            memcmp(output[0], output[1], sizeof output[0])) {
            printf("core: FAIL hz=%u off=%d step=%d\n", hz, off, j);
            return 0;
        }
    }
    return 1;
}

static uint32_t median(uint32_t *x)
{
    for (int i = 1; i < RUNS; i++) {
        uint32_t value = x[i];
        int j = i;
        while (j && x[j - 1] > value) {
            x[j] = x[j - 1];
            j--;
        }
        x[j] = value;
    }
    return x[RUNS / 2];
}

static __attribute__((noinline)) uint32_t measure(int side, view v, unsigned hz, int room)
{
    gfx_surface_t s = surface(0, v);
    player_rate_t r;
    player_rate_start(&r, hz);
    size_t made;
    unsigned reps = hz ? (room < 100 ? 16 : 4) : (v.r <= 2 ? 32 : 1);
    if (hz) {
        __typeof__(&player_resample) fn = side ? player_resample : original_resample;
        uint32_t start = esp_cpu_get_cycle_count();
        for (unsigned i = 0; i < reps; i++)
            fn(&r, input + v.offset, 1152, output[0] + v.offset, room, &made);
        return esp_cpu_get_cycle_count() - start;
    }
    __typeof__(&gfx_clear) fn = side ? gfx_clear : original_clear;
    uint32_t start = esp_cpu_get_cycle_count();
    for (unsigned i = 0; i < reps; i++)
        fn(&s, (uint16_t)(0x673a + i));
    return esp_cpu_get_cycle_count() - start;
}

static void bench(view v, unsigned hz, int room)
{
    uint32_t a[RUNS + 1], b[RUNS + 1];
    /* Slot RUNS is warm-up. Alternate the order of the measured pairs. */
    for (int i = RUNS; i >= 0; i--) {
        uint32_t first = measure(i & 1, v, hz, room);
        uint32_t second = measure(!(i & 1), v, hz, room);
        a[i] = i & 1 ? second : first;
        b[i] = i & 1 ? first : second;
    }
    printf("core: %s %u %d off=%d A=%lu B=%lu\n",
           hz        ? "rate"
           : v.white ? "white"
                     : "rgb",
           hz ? hz : (unsigned)v.n, hz ? room : v.r, v.offset, (unsigned long)median(a),
           (unsigned long)median(b));
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(500));

    static const view cases[] = {{0, 240, 136, 0, 0, 240, 136, 0}, {0, 240, 135, 0, 0, 240, 135, 2},
                                 {0, 239, 135, 0, 1, 239, 133, 6}, {0, 240, 135, 7, 3, 226, 124, 0},
                                 {0, 240, 135, 0, 10, 240, 1, 0},  {0, 15, 2, 0, 0, 15, 1, 2},
                                 {1, 240, 135, 0, 0, 240, 135, 0}, {1, 240, 135, 0, 0, 240, 135, 4},
                                 {1, 240, 135, 1, 6, 217, 119, 0}, {1, 240, 135, 0, 2, 240, 1, 0}};
    static const unsigned rates[] = {8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000};
    for (int white = 0; white <= 1; white++)
        for (int off = 0; off < 16; off += white ? 1 : 2)
            for (int w = 1; w <= 100; w++) {
                if (!verify_view((view){white, w, 5, 0, 1, w, 3, off}) ||
                    !verify_view((view){white, w, 5, 1, 1, w - 2, 3, off}))
                    goto fail;
            }
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++)
        if (!verify_view(cases[i]))
            goto fail;
    puts("core: graphics same");
    for (int i = 0; i < 1200; i++)
        input[i] = (int16_t)rnd();
    for (unsigned i = 0; i < sizeof rates / sizeof *rates; i++)
        for (int off = 0; off < 8; off++)
            if (!verify_rate(rates[i], off))
                goto fail;
    puts("core: rate same");
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++)
        bench(cases[i], 0, 0);
    for (unsigned i = 0; i < sizeof rates / sizeof *rates; i++)
        bench(cases[0], rates[i], 256);
    bench(cases[1], 48000, 17);
    bench(cases[1], 32000, 255);
    bench(cases[1], 48000, 1024);
    puts("core: done");
    fflush(stdout);
    return;
fail:
    puts("core: FAIL");
    fflush(stdout);
}
