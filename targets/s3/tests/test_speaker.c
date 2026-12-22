#include "test.h"
#include "es8311.h"
#include "sumios/system.h"
#include "../bus.h"
#include "../speaker.h"

#define S3_I2S_TEST
#include "../i2s.c"

static unsigned now, writes, nack, times[32];
static uint8_t regs[32], values[32];

bool s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count)
{
    CHECK(started);
    CHECK_EQ(address, 0x18);
    CHECK_EQ(count, 1);
    CHECK(writes < 32);
    if (writes >= 32)
        return false;
    times[writes] = now;
    regs[writes] = reg;
    values[writes++] = *data;
    return writes != nack;
}

static void reset(void)
{
    CHECK(!started);
    CHECK(!s3_speaker_pending());
    memset(&audio_model, 0, sizeof audio_model);
    audio_model.period = 3;
    audio_model.mux[2] = 0x3c2;
    audio_model.route[2] = 6;
    audio_model.sys[6] = 0x80000000;
    audio_model.sys[9] = 64;
    now = UINT32_MAX - 25;
    writes = nack = 0;
}

static void released(void)
{
    CHECK(!started);
    CHECK_EQ(audio_model.mux[2], 0x3c2);
    CHECK_EQ(audio_model.route[2], 6);
    CHECK_EQ(audio_model.sys[6], 0x80000000);
    /* The GDMA stays on for its other users. */
    CHECK_EQ(audio_model.sys[7], 64);
    CHECK_EQ(audio_model.sys[9], 0);
}

static void descriptors(void)
{
    reset();
    audio_model.period = 0;
    CHECK(s3_tx_start());
    CHECK(!s3_tx_start());
    CHECK_EQ(audio_model.i2s[0x34 / 4], 0x24000003);
    CHECK_EQ(audio_model.i2s[0x3c / 4], 0x8049993);
    CHECK_EQ(audio_model.i2s[0x54 / 4], 0x10001);
    CHECK_EQ(audio_model.dma[0x60 / 4], 12);
    CHECK_EQ(audio_model.dma[0x64 / 4], 4096);
    CHECK_EQ(audio_model.dma[0xa8 / 4], 3);
    CHECK_EQ(audio_model.route[0], 1024 + 22);
    CHECK_EQ(audio_model.route[1], 1024 + 25);
    CHECK_EQ(audio_model.route[2], 1024 + 24);
    int16_t *p;
    CHECK_EQ(s3_tx_take(&p), 0);
    for (unsigned i = 0; i < 50; ++i) {
        retire();
        CHECK_EQ(s3_tx_take(&p), 1);
        CHECK(p == blocks[i % S3_BUFFERS]);
        CHECK_EQ(s3_tx_take(&p), -1);
        p[0] = 1;
        s3_tx_publish(false);
        CHECK_EQ(s3_tx_take(&p), 0);
    }
    CHECK_EQ(audio_model.audible, 40);
    CHECK_EQ(audio_model.silent, 10);
    /* Let the CPU miss a whole queue. An owned block must not play twice. */
    for (unsigned i = 0; i <= S3_BUFFERS; ++i)
        retire();
    CHECK_EQ(audio_model.audible, 50);
    CHECK_EQ(s3_tx_take(&p), -1);
    s3_tx_stop();
    released();
    reset();
    audio_model.stuck = true;
    CHECK(!s3_tx_start());
    released();
}

static void microphone(void)
{
    reset();
    audio_model.period = 0;
    audio_model.mux[5] = 0x321;
    audio_model.input = 0x80;
    CHECK(s3_rx_start());
    CHECK(!s3_tx_start());
    CHECK_EQ(audio_model.i2s[0x30 / 4], 0x24000003);
    CHECK_EQ(audio_model.i2s[0x38 / 4], 0x8049993);
    CHECK_EQ(audio_model.i2s[0x50 / 4], 0x10001);
    CHECK_EQ(audio_model.i2s[0x64 / 4], 512);
    CHECK_EQ(audio_model.dma[0x48 / 4], 3);
    CHECK_EQ(audio_model.route[0], 1024 + 26);
    CHECK_EQ(audio_model.route[1], 0);
    CHECK_EQ(audio_model.route[2], 1024 + 27);
    CHECK_EQ(audio_model.input, 128 + 46);
    int16_t *p;
    const int16_t *samples;
    CHECK_EQ(s3_tx_take(&p), -1);
    CHECK_EQ(s3_rx_take(&samples), 0);
    for (unsigned i = 0; i < 50; ++i) {
        capture();
        CHECK_EQ(s3_rx_take(&samples), 1);
        CHECK(samples == blocks[i % S3_BUFFERS]);
        CHECK_EQ(s3_rx_take(&samples), -1);
        s3_tx_publish(false);
        CHECK_EQ(s3_rx_take(&samples), -1);
        s3_rx_release();
        CHECK_EQ(s3_rx_take(&samples), 0);
    }
    for (unsigned i = 0; i <= S3_BUFFERS; ++i)
        capture();
    CHECK_EQ(s3_rx_take(&samples), -1);
    s3_rx_stop();
    CHECK_EQ(audio_model.mux[5], 0x321);
    CHECK_EQ(audio_model.input, 0x80);
    released();
    reset();
    audio_model.stuck = true;
    CHECK(!s3_rx_start());
    released();
    reset();
    CHECK(s3_rx_start());
    capture();
    ring[0].flags -= 4096;
    CHECK_EQ(s3_rx_take(&samples), -1);
    s3_rx_stop();
    released();
}

static int turn(unsigned volume)
{
    unsigned before = writes;
    int delay = s3_speaker_step(now, volume);
    CHECK(writes <= before + 1);
    if (delay >= 0)
        now += delay;
    return delay;
}

static int finish(unsigned volume)
{
    for (unsigned i = 0; i < 5000; ++i) {
        int result = turn(volume);
        if (result < 0)
            return result;
    }
    CHECK(0);
    return 0;
}

static void play(void)
{
    reset();
    os_tone(880, 40);
    CHECK_EQ(finish(6), S3_SILENT);
    CHECK_EQ(writes, 16);
    CHECK_EQ(audio_model.audible, 8);
    CHECK(audio_model.silent > 10);
    CHECK_EQ(regs[0], 0);
    CHECK_EQ(values[0], 0x1f);
    CHECK(times[1] - times[0] >= 2);
    CHECK_EQ(values[2], 0xb5);
    CHECK_EQ(values[3], 0x18);
    CHECK_EQ(values[10], 0x80);
    CHECK(times[11] - times[10] >= 20);
    CHECK_EQ(regs[11], 0x32);
    CHECK_EQ(values[11], 159);
    CHECK(times[12] - times[11] >= 1000);
    CHECK_EQ(values[12], 0);
    CHECK(times[13] - times[12] >= 40);
    CHECK_EQ(values[14], 0xfc);
    CHECK_EQ(values[15], 0x1f);
    released();

    reset();
    os_tone(880, 40);
    CHECK_EQ(finish(0), S3_SILENT);
    CHECK_EQ(writes, 0);
    os_tone(880, 400);
    for (unsigned i = 0; i < 1000 && !audio_model.audible; ++i)
        CHECK(turn(4) >= 0);
    CHECK(audio_model.audible);
    os_tone(0, 0);
    CHECK_EQ(finish(0), S3_SILENT);
    released();
}

static void faults(void)
{
    for (unsigned bad = 1; bad <= 16; ++bad) {
        reset();
        nack = bad;
        os_tone(880, 40);
        CHECK_EQ(finish(5), S3_SPEAKER_ERROR);
        CHECK_EQ(regs[writes - 1], 0);
        CHECK_EQ(values[writes - 1], 0x1f);
        released();
    }
    reset();
    audio_model.period = 0;
    os_tone(880, 40);
    CHECK_EQ(finish(6), S3_SPEAKER_ERROR);
    released();
    reset();
    audio_model.stuck = true;
    os_tone(880, 40);
    CHECK_EQ(finish(6), S3_SPEAKER_ERROR);
    CHECK_EQ(writes, 0);
    released();
}

int main(void)
{
    descriptors();
    microphone();
    play();
    faults();
    play();
    TEST_END();
}
