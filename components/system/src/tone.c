/* os_tone: a task on core 0 that makes the sine and feeds it to the sound chip, which is on only
 * while there is something to hear and for a moment after, so that a quick series of tones does
 * not switch it on and off for each. */
#include "board/audio.h"
#include "cardos/system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "synth.h"
#include "system/services.h"

enum {
    BLOCK = 256, /* Frames made at a time, 5.8 ms. */
    HOLD_MS = 1000,
    STACK = 3072,
    PRIORITY = 6, /* Above the screen, so that sound does not stutter. */
    CORE = 0,
};

typedef struct {
    unsigned hz, ms;
} tone_t;

static QueueHandle_t requests;

static void run(void *unused)
{
    static int16_t block[2 * BLOCK];
    synth_t synth = {0};
    bool on = false, sounding = false;
    for (;;) {
        tone_t t;
        TickType_t wait = !on ? portMAX_DELAY : sounding ? 0 : pdMS_TO_TICKS(HOLD_MS);
        if (xQueueReceive(requests, &t, wait)) {
            synth_tone(&synth, t.hz, t.ms);
            if (!on && !synth.left)
                continue;
            if (!on && !audio_start())
                continue;
            on = true;
        } else if (!sounding) {
            audio_stop();
            on = false;
            continue;
        }
        sounding = synth_fill(&synth, block, BLOCK);
        audio_play(block, BLOCK);
    }
}

static void ask(unsigned hz, unsigned ms)
{
    const tone_t t = {hz, ms};
    xQueueOverwrite(requests, &t);
}

void os_tone(unsigned hz, unsigned ms)
{
    static StaticQueue_t queue;
    static uint8_t room[sizeof(tone_t)];
    static StaticTask_t task;
    static StackType_t stack[STACK];
    app_hold();
    if (!requests) {
        requests = xQueueCreateStatic(1, sizeof(tone_t), room, &queue);
        xTaskCreateStaticPinnedToCore(run, "tone", STACK, NULL, PRIORITY, stack, &task, CORE);
    }
    ask(hz, ms);
    app_release();
}

void tone_end(void)
{
    if (requests)
        ask(0, 0);
}
