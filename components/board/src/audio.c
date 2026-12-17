#include "board/audio.h"

#include "board/pins.h"
#include "driver/i2s_std.h"
#include "es8311.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2c.h"

enum {
    ADDRESS = 0x18,
    TIMEOUT_MS = 20,
    /* Ten hold 58 ms. A block is due when one has played, so 52 ms must outlast an erase of 4 KB,
     * which stands still for 17 to 24 ms on this flash, and a frame to decode. */
    BUFFERS = 10,
    BUFFER_FRAMES = 256,
    QUEUE_MS = BUFFERS * BUFFER_FRAMES * 1000 / AUDIO_RATE + 1,
    RESET_MS = 2,
    WAKE_MS = 20, /* The codec's own sequence, which keeps the output from jumping. */
    FADE_MS = 40, /* 0.25 dB per 4 frames, from 0 dB to the bottom of the register. */
};

static i2c_master_dev_handle_t codec;
static i2s_chan_handle_t out;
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

static bool connect(void)
{
    codec = i2c_device(ADDRESS);
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.dma_desc_num = BUFFERS;
    channel.dma_frame_num = BUFFER_FRAMES;
    channel.auto_clear = true; /* Silence, not the last buffer again, when nothing comes. */
    if (i2s_new_channel(&channel, &out, NULL) != ESP_OK)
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
                .dout = PIN_SOUND_OUT,
                .din = I2S_GPIO_UNUSED,
            },
    };
    if (i2s_channel_init_std_mode(out, &format) == ESP_OK)
        return true;
    i2s_del_channel(out);
    out = NULL;
    return false;
}

bool audio_start(void)
{
    /* The channel's buffers come from memory that an app may have taken. */
    if (!out && !connect())
        return false;
    /* The codec runs on the bit clock, so that comes first. */
    if (i2s_channel_enable(out) != ESP_OK)
        return false;
    put(ES_RESET, 0x1f);
    wait_ms(RESET_MS);
    put(ES_RESET, 0x00);
    put(ES_CLOCK, 0xb5);         /* All from the bit clock, DAC only. */
    put(ES_CLOCK_FACTORS, 0x18); /* x8: 32 bit clocks per frame make 256. */
    put(ES_SERIAL_IN, 0x0c);     /* I2S, 16 bits, left channel. */
    put(ES_DAC_VOLUME, 0x00);
    put(ES_DAC_RAMP, 0x18); /* Volume changes glide by 0.25 dB per 4 frames, no equaliser. */
    put(ES_POWER, 0x01);
    put(ES_DAC_POWER, 0x00);
    put(ES_OUTPUT, 0x10);
    put(ES_RESET, 0x80);
    wait_ms(WAKE_MS);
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
    put(ES_DAC_VOLUME, 0x00);
    wait_ms(FADE_MS);
    put(ES_DAC_POWER, 0x02);
    put(ES_POWER, 0xfc);
    put(ES_RESET, 0x1f); /* As the user guide says for the least current. */
    ESP_ERROR_CHECK(i2s_channel_disable(out));
}

void audio_volume(int level)
{
    volume = es8311_volume(level);
    if (on)
        put(ES_DAC_VOLUME, volume);
}
