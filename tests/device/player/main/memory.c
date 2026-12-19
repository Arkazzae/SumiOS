/* Build with -DPLAYER_MEMORY=1 and a separate build directory and sdkconfig. The real stream and
 * sound tasks run, without starting the sound chip, touching the card or requesting a network. */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "player/machine.h"
#include "player/ring.h"
#include "radio/radio.h"
#include "system/play.h"
#include "../../../test.h"

enum { CAPS = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, FRAME = 417, BYTES = 160 * FRAME };
static size_t pos;
static atomic_uint limit, small, checks, holds;
static atomic_bool blocked, transient;

/* A repeating silent MPEG-1 Layer III frame, 128 kbit/s mono, no padding, no spectral data. */
bool __wrap_files_play_open(const char *path, uint32_t *size)
{
    pos = 0;
    *size = BYTES;
    if (!strcmp(path, "/slow")) {
        int64_t end = esp_timer_get_time() + 2000000;
        blocked = true;
        while (blocked && esp_timer_get_time() < end)
            vTaskDelay(1);
        return true;
    }
    return !strcmp(path, "/silence");
}

int __wrap_files_play_read(void *to, size_t size)
{
    static const uint8_t frame[FRAME] = {0xff, 0xfb, 0x90, 0xc0};
    size_t done = 0;
    while (done < size && pos < BYTES) {
        size_t left = FRAME - pos % FRAME;
        size_t n = left < size - done ? left : size - done;
        memcpy((uint8_t *)to + done, frame + pos % FRAME, n);
        done += n;
        pos += n;
    }
    return (int)done;
}

bool __wrap_files_play_seek(uint32_t at)
{
    pos = at;
    return at < BYTES;
}

void __wrap_files_play_close(void) {}
void __wrap_wifi_hold(void) { holds++; }
void __wrap_wifi_release(void) { holds--; }

bool __wrap_audio_start(void)
{
    abort();
}

bool __wrap_wifi_facts(wifi_facts_t *out)
{
    out->state = RADIO_OFF;
    out->version = 1;
    return true;
}

bool __wrap_radio_room(size_t need)
{
    static TickType_t first;
    CHECK_EQ(need, RADIO_NEED_TLS);
    TickType_t tick = xTaskGetTickCount();
    if (checks++ == 0)
        first = tick;
    return transient && tick != first;
}

/* Reject just the ring sizes during a trial, without filling up the heap used by the RTOS. */
void *__real_heap_caps_malloc(size_t size, uint32_t caps);
void *IRAM_ATTR __wrap_heap_caps_malloc(size_t size, uint32_t caps)
{
    if (caps == CAPS && (size == PLAYER_RING || size == PLAYER_RING_SMALL) && limit) {
        if (size > limit)
            return NULL;
        small++;
    }
    return __real_heap_caps_malloc(size, caps);
}

static bool play(const char *path)
{
    const os_track_t track = {.source = path, .title = "Test"};
    return os_play(&track, 1, 0);
}

static bool until(int state, int why)
{
    int64_t end = esp_timer_get_time() + 2500000;
    do {
        os_playing_t f;
        bool has = os_playing(&f);
        if (!has ? state == -1 : f.state == state && f.why == why)
            return true;
        vTaskDelay(1);
    } while (esp_timer_get_time() < end);
    return false;
}

static void stopped(void)
{
    CHECK(until(-1, 0));
    vTaskDelay(pdMS_TO_TICKS(40)); /* Idle task frees the stream stack. */
    CHECK_EQ(holds, 0);
    CHECK(heap_caps_check_integrity_all(false));
}

static void stop(void)
{
    os_stop();
    stopped();
}

static void congest(void)
{
    CHECK(play("/slow"));
    int64_t end = esp_timer_get_time() + 1500000;
    while (!blocked && esp_timer_get_time() < end)
        vTaskDelay(1);
    CHECK(blocked);
    for (int i = 0; i < 16; i++)
        os_pause(true);
}

static size_t available(void)
{
    return heap_caps_get_free_size(CAPS);
}

static void run(void *unused)
{
    puts("player-memory: start");
    CHECK(play("/silence"));
    CHECK(until(OS_PLAYING, OS_PLAY_FINE));
    os_pause(true);
    CHECK(until(OS_PAUSED, OS_PLAY_FINE));
    size_t paused = available();
    CHECK(play("/missing"));
    CHECK(until(OS_BROKEN, OS_PLAY_REFUSED));
    CHECK(available() >= paused + PLAYER_RING);
    CHECK(play("/silence"));
    CHECK(until(OS_PLAYING, OS_PLAY_FINE));
    stop();

    size_t start = available(), largest = heap_caps_get_largest_free_block(CAPS);
    limit = 1;
    CHECK(!play("/silence"));
    CHECK_EQ(available(), start);
    for (int i = 0; i < 20; i++) {
        limit = i & 1 ? PLAYER_RING_SMALL : 0;
        CHECK(play("/silence"));
        CHECK(until(OS_PLAYING, OS_PLAY_FINE));
        vTaskDelay(pdMS_TO_TICKS(40));
        stop();
    }
    limit = 0;
    CHECK_EQ(small, 10);
    congest();
    CHECK(play("/missing"));
    blocked = false;
    CHECK(until(OS_BROKEN, OS_PLAY_REFUSED));
    stop();
    congest();
    os_stop();
    blocked = false;
    stopped();
    CHECK(play("https://example.invalid/"));
    CHECK(until(OS_BROKEN, OS_PLAY_NO_MEMORY));
    CHECK_EQ(checks, 3); /* Full ring twice, then the smaller ring. */
    CHECK_EQ(holds, 0);
    stop();

    /* The loader releases its reservation on the next tick. Wi-Fi stays offline. The long
     * pause below must release the full ring, showing that the retry avoided shrinking it. */
    checks = 0;
    transient = true;
    CHECK(play("https://example.invalid/"));
    CHECK(until(OS_STARTING, OS_PLAY_FINE));
    vTaskDelay(pdMS_TO_TICKS(100));
    CHECK_EQ(holds, 1);
    CHECK_EQ(checks, 2);
    size_t connected = available();
    os_pause(true);
    CHECK(until(OS_PAUSED, OS_PLAY_FINE));
    vTaskDelay(pdMS_TO_TICKS(PLAYER_HOLD_US / 1000 + 100));
    CHECK_EQ(holds, 0);
    CHECK(available() >= connected + PLAYER_RING);
    os_pause(false);
    CHECK(until(OS_STARTING, OS_PLAY_FINE));
    CHECK_EQ(holds, 1);
    CHECK_EQ(checks, 3); /* No retry on resume when memory is available. */
    stop();

    /* Plain HTTP can wait for Wi-Fi even if TLS would not fit. */
    checks = 0;
    transient = false;
    CHECK(play("http://example.invalid/"));
    CHECK(until(OS_STARTING, OS_PLAY_FINE));
    vTaskDelay(pdMS_TO_TICKS(100));
    CHECK_EQ(holds, 1);
    CHECK_EQ(checks, 0);
    stop();

    play_stats_t s;
    play_stats(&s, false);
    CHECK(s.frames > 0);
    CHECK_EQ(available(), start);
    CHECK(heap_caps_get_largest_free_block(CAPS) >= largest);
    printf("player-memory: free %u -> %u, largest %u -> %u, decoded %u\n", (unsigned)start,
           (unsigned)available(), (unsigned)largest, (unsigned)heap_caps_get_largest_free_block(CAPS),
           (unsigned)s.frames);
    printf("player-memory: done, %d failed\n", test_failures);
    vTaskDelete(NULL);
}

void app_main(void)
{
    play_silent(59);
    xTaskCreatePinnedToCore(run, "test", 8192, NULL, 4, NULL, 1);
}
