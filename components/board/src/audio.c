#include "board/audio.h"
#include <stdatomic.h>

#include "board/pins.h"
#include "driver/i2s_std.h"
#include "es8311.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2c.h"

enum {
    TIMEOUT_MS = 20,
    /* Ten hold 58 ms. A block is due when one has played, so 52 ms must outlast an erase of 4 KB,
     * which stands still for 17 to 24 ms on this flash, and a frame to decode. */
    BUFFERS = 10,
    BUFFER_FRAMES = 256,
    QUEUE_MS = BUFFERS * BUFFER_FRAMES * 1000 / AUDIO_RATE + 1,
};

static i2c_master_dev_handle_t codec;
static i2s_chan_handle_t out, in;
static atomic_bool busy;
static volatile uint8_t volume = 0xbf - 5 * VOLUME_STEP_DB * 2; /* Level 5. */
static volatile bool on;

static void put(uint8_t reg, uint8_t value)
{
    i2c_master_transmit(codec, (uint8_t[]){reg, value}, 2, TIMEOUT_MS);
}

static void wait_ms(int ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static void sequence(const es8311_write_t *steps, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        put(steps[i].reg, steps[i].value);
        if (steps[i].wait_ms)
            wait_ms(steps[i].wait_ms);
    }
}

static bool connect(bool mic)
{
    if (!codec)
        codec = i2c_device(ES_ADDRESS);
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.dma_desc_num = BUFFERS;
    channel.dma_frame_num = BUFFER_FRAMES;
    channel.auto_clear = true; /* Silence, not the last buffer again, when nothing comes. */
    if (mic)
        channel.dma_desc_num = 16;
    if (i2s_new_channel(&channel, mic ? NULL : &out, mic ? &in : NULL) != ESP_OK)
        return false;
    const i2s_std_config_t format = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_RATE),
        .slot_cfg =
            I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg =
            {
                .mclk = I2S_GPIO_UNUSED,
                .bclk = PIN_SOUND_CLOCK,
                .ws = PIN_SOUND_FRAME,
                .dout = mic ? I2S_GPIO_UNUSED : PIN_SOUND_OUT,
                .din = mic ? PIN_SOUND_IN : I2S_GPIO_UNUSED,
            },
    };
    i2s_chan_handle_t *stream = mic ? &in : &out;
    if (i2s_channel_init_std_mode(*stream, &format) == ESP_OK)
        return true;
    i2s_del_channel(*stream);
    *stream = NULL;
    return false;
}

bool audio_start(void)
{
    /* The channel's buffers come from memory that an app may have taken. */
    if (atomic_exchange(&busy, true))
        return false;
    /* The codec runs on the bit clock, so that comes first. */
    if ((!out && !connect(false)) || i2s_channel_enable(out) != ESP_OK) {
        atomic_store(&busy, false);
        return false;
    }
    sequence(es8311_wake, ES_WAKE_COUNT);
    on = true;
    put(ES_DAC_VOLUME, volume);
    return true;
}

void audio_play(const int16_t *samples, size_t count)
{
    size_t done;
    i2s_channel_write(out, samples, count * sizeof *samples, &done, portMAX_DELAY);
}

void audio_stop(void)
{
    wait_ms(QUEUE_MS);
    on = false;
    sequence(es8311_sleep, ES_SLEEP_COUNT);
    ESP_ERROR_CHECK(i2s_channel_disable(out));
    atomic_store(&busy, false);
}

bool microphone_start(void)
{
    if (atomic_exchange(&busy, true))
        return false;
    if (out) {
        if (i2s_del_channel(out) != ESP_OK) {
            atomic_store(&busy, false);
            return false;
        }
        out = NULL;
    }
    if (!connect(true) || i2s_channel_enable(in) != ESP_OK) {
        if (in)
            i2s_del_channel(in);
        in = NULL;
        atomic_store(&busy, false);
        return false;
    }
    /* ES8311, docs/hardware.md section 5. The ADC uses the same clock
     * as the DAC. The serial output is left-channel 16-bit I2S. */
    static const es8311_write_t wake[] = {{0, 0x1f, 2},    {0, 0, 0},       {0x01, 0xba, 0},
                                          {0x02, 0x18, 0}, {0x0a, 0x0c, 0}, {0x0d, 1, 0},
                                          {0x0e, 2, 0},    {0x14, 0x10, 0}, {0x17, 0xbf, 0},
                                          {0x1c, 0x6a, 0}, {0, 0x80, 20}};
    sequence(wake, sizeof wake / sizeof *wake);
    return true;
}

size_t microphone_read(int16_t *samples, size_t count)
{
    size_t total = 0;
    while (total < count) {
        int16_t frame[256];
        size_t bytes = 0, left = count - total;
        i2s_channel_read(in, frame, left < 64 ? left * 8 : sizeof frame, &bytes, 0);
        if (!bytes)
            break;
        for (size_t i = 0; i + 3 < bytes / 2; i += 4)
            samples[total++] =
                (int16_t)(((int)frame[i] + frame[i + 1] + frame[i + 2] + frame[i + 3]) / 4);
    }
    return total;
}

void microphone_stop(void)
{
    put(0x0d, 0xfc);
    put(0x0e, 0x6a);
    put(0, 0);
    i2s_channel_disable(in);
    i2s_del_channel(in);
    in = NULL;
    atomic_store(&busy, false);
}

void audio_volume(int level)
{
    volume = es8311_volume(level);
    if (on)
        put(ES_DAC_VOLUME, volume);
}
