#include "test.h"
#include "codec_model.h"
#include "sumios/system.h"
#include "../bus.h"
#include "../speaker.h"

#define S3_I2S_TEST
#include "../i2s.c"

static unsigned now, writes, times[64];
static uint8_t regs[64], values[64];

bool s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count)
{
    CHECK(started);
    CHECK_EQ(address, 0x18);
    CHECK_EQ(count, 1);
    CHECK(writes < 64);
    if (writes >= 64)
        return false;
    times[writes] = now;
    regs[writes] = reg;
    values[writes++] = *data;
    return codec_write(reg, *data, now);
}

bool s3_bus_read(uint8_t address, uint8_t reg, uint8_t *data, size_t count)
{
    CHECK(address == ES_ADDRESS && count == 1);
    return codec_read(reg, data, now);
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
    writes = codec.moves = 0;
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

enum {
    COLD = ES_CHARGE_COUNT + ES_PLAY_COUNT + 1 + ES_PARK_COUNT,
    STANDING = ES_PLAY_COUNT + 1 + ES_PARK_COUNT,
};

static bool standing(void)
{
    return es8311_stands(codec.regs[ES_RESET], codec.regs[ES_POWER], codec.regs[ES_OUTPUT]) &&
           !codec.regs[ES_DAC_POWER] && !codec.regs[ES_DAC_VOLUME];
}

/* What an app that beeps does to the chip. */
static void beep(void)
{
    writes = codec.moves = 0;
    os_tone(880, 40);
    CHECK_EQ(finish(6), S3_SILENT);
    CHECK(standing());
    released();
}

static void play(void)
{
    reset();
    codec_reset();
    beep();
    CHECK_EQ(writes, COLD);
    CHECK_EQ(audio_model.audible, 8);
    CHECK(audio_model.silent > 10);
    CHECK_EQ(regs[0], ES_RESET);
    CHECK_EQ(values[0], 0x1f);
    CHECK(times[1] - times[0] >= 2);
    CHECK_EQ(codec.regs[ES_CLOCK], 0xb5);
    CHECK_EQ(codec.regs[ES_CLOCK_FACTORS], 0x18);
    CHECK_EQ(codec.regs[ES_SERIAL_IN], 0x0c);
    unsigned level = ES_CHARGE_COUNT + ES_PLAY_COUNT;
    CHECK_EQ(regs[level], ES_DAC_VOLUME);
    CHECK_EQ(values[level], 159);
    CHECK(times[level] - times[0] < 150);
    CHECK(times[level + 1] - times[level] >= 1000);
    CHECK_EQ(values[level + 1], 0);
    CHECK(now - times[level + 1] >= 40); /* The clock runs on through the fade. */

    /* Every later sound leaves the bias alone and starts sooner. */
    for (unsigned i = 0; i < 5; ++i) {
        beep();
        CHECK_EQ(writes, STANDING);
        CHECK_EQ(codec.moves, 0);
        CHECK(times[ES_PLAY_COUNT] - times[0] < 20);
    }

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
    CHECK_EQ(codec.moves, 0);
    released();
}

/* The passes of the main loop for some milliseconds. */
static void pass(unsigned ms, bool dark)
{
    while (ms--) {
        ++now;
        s3_speaker_dark(dark, now);
        if (s3_speaker_pending())
            s3_speaker_step(now, 6);
    }
}

static void dark(void)
{
    reset();
    codec_reset();
    pass(100000, true); /* It never had power. */
    CHECK_EQ(writes, 0);
    pass(1, false);
    beep();
    writes = codec.moves = 0;
    pass(200000, false);
    pass(29000, true);
    pass(1, false);
    pass(29000, true);
    os_tone(880, 40);
    pass(29000, true);
    CHECK_EQ(codec.moves, 0);
    writes = 0;
    pass(5000, true);
    CHECK_EQ(writes, ES_DOWN_COUNT);
    CHECK_EQ(codec.regs[ES_POWER], ES_POWER_OFF);
    CHECK_EQ(codec.regs[ES_RESET], 0x1f);
    released();
    pass(100000, true);
    CHECK_EQ(writes, ES_DOWN_COUNT);

    /* A sound on the dark screen, as of a timer, and one that comes on the way down. */
    writes = 0;
    os_tone(880, 40);
    pass(3000, true);
    CHECK_EQ(writes, COLD);
    CHECK(standing());
    writes = 0;
    pass(28300, true);
    CHECK(started && writes);
    os_tone(880, 40);
    pass(3000, true);
    CHECK(standing());
    CHECK_EQ(writes, ES_DOWN_COUNT + COLD);
}

/* The system starts again, and the chip is as it was. */
static void warm(void)
{
    CHECK(es8311_stands(0x80, 0x02, 0x10) && es8311_stands(0x80, 0x01, 0x10));
    CHECK(!es8311_stands(0x1f, 0x02, 0x10) && !es8311_stands(0x80, 0x00, 0x10));
    CHECK(!es8311_stands(0x80, 0xfa, 0x10) && !es8311_stands(0x80, 0x02, 0x00));
    reset();
    codec_reset();
    codec_stand(now);
    beep();
    CHECK_EQ(writes, STANDING);
    CHECK_EQ(codec.moves, 0);
    /* In the middle of a sound, and of a recording. */
    codec.regs[ES_DAC_VOLUME] = 0xbf;
    codec.regs[ES_CLOCK] = 0xba;
    beep();
    CHECK_EQ(codec.moves, 0);
    /* In the middle of the charge: from its start. */
    codec.regs[ES_OUTPUT] = 0;
    codec.regs[ES_POWER] = 1;
    codec.since = now;
    beep();
    CHECK_EQ(writes, COLD);
    /* As the recorder of an older system left it. */
    codec_reset();
    codec.regs[ES_RESET] = 0;
    beep();
    CHECK_EQ(writes, COLD);
    /* The dark screen also finds what an earlier run left. */
    reset();
    codec_reset();
    codec_stand(now);
    pass(1, false);
    pass(40000, true);
    CHECK_EQ(codec.regs[ES_POWER], ES_POWER_OFF);
}

static void faults(void)
{
    for (unsigned bad = 1; bad <= COLD; ++bad) {
        reset();
        codec_reset();
        codec.nack = bad;
        os_tone(880, 40);
        CHECK_EQ(finish(5), S3_SPEAKER_ERROR);
        CHECK_EQ(regs[writes - 1], ES_RESET);
        CHECK_EQ(values[writes - 1], 0x1f);
        CHECK_EQ(codec.regs[ES_POWER], ES_POWER_OFF);
        released();
    }
    for (unsigned bad = 1; bad <= ES_DOWN_COUNT; ++bad) {
        reset();
        codec_reset();
        codec_stand(now);
        pass(1, false);
        codec.nack = bad;
        pass(40000, true);
        CHECK_EQ(writes, ES_DOWN_COUNT);
        released();
    }
    /* A chip that cannot be read is started from nothing. */
    reset();
    codec_reset();
    codec.silent = true;
    os_tone(880, 40);
    CHECK_EQ(finish(5), S3_SILENT);
    CHECK_EQ(writes, COLD);
    /* The DMA fails: the codec did nothing wrong and keeps its bias. */
    reset();
    codec_reset();
    codec_stand(now);
    audio_model.period = 0;
    os_tone(880, 40);
    CHECK_EQ(finish(6), S3_SPEAKER_ERROR);
    CHECK_EQ(codec.moves, 0);
    CHECK(standing());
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
    dark();
    warm();
    faults();
    play();
    TEST_END();
}
