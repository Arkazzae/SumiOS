/* Only the host test and the scripted cold boot replace I2S and GDMA. */
#pragma once
#ifdef S3_AUDIO_SESSION
#include "../clock.h"
#endif

/* A test may let the DMA go on whenever the driver looks at an owner bit. */
#ifndef S3_DMA_MOVES
#define S3_DMA_MOVES()
#endif
#define OWNED(n) (owned(n))

static struct {
    uint32_t i2s[26], dma[43], sys[10], gpio[14], mux[6], route[3], input;
    unsigned period, ticks, tail, audible, silent, retired;
    bool stuck;
} audio_model = {.period = 3};

static void retire(void)
{
    if (!(audio_model.i2s[9] & 4) || !(audio_model.dma[32] & (1u << 21)))
        return;
    unsigned n = audio_model.tail;
    if (ring[n].flags != 0xc0200200u ||
        ring[n].address != (uint32_t)(uintptr_t)blocks[n] ||
        ring[n].next != (uint32_t)(uintptr_t)&ring[(n + 1) % S3_BUFFERS]) {
        audio_model.dma[26] |= 4;
        return;
    }
    bool sound = false;
    for (unsigned j = 0; j < S3_FRAMES; ++j)
        sound |= blocks[n][j] != 0;
    audio_model.audible += sound;
    audio_model.silent += !sound;
    audio_model.tail = (n + 1) % S3_BUFFERS;
    ++audio_model.retired;
    ring[n].flags &= ~OWNER;
}

static bool owned(unsigned n)
{
    S3_DMA_MOVES();
    return ring[n].flags & OWNER;
}

static void capture(void)
{
    if (!(audio_model.i2s[8] & 4) || !(audio_model.dma[8] & (1u << 22)))
        return;
    unsigned n = audio_model.tail;
    if (ring[n].flags != 0x80000200u ||
        ring[n].address != (uint32_t)(uintptr_t)blocks[n] ||
        ring[n].next != (uint32_t)(uintptr_t)&ring[(n + 1) % S3_BUFFERS]) {
        audio_model.dma[2] |= 8;
        return;
    }
    memset(blocks[n], 0, sizeof blocks[n]);
    audio_model.tail = (n + 1) % S3_BUFFERS;
    ++audio_model.retired;
    ring[n].flags = 0x40200200u;
}

static uint32_t *audio_register(uint32_t address)
{
    if (address == 0x6000f020 && !audio_model.stuck)
        audio_model.i2s[8] &= ~(1u << 8);
    bool poll = address == 0x6003f068 || address == 0x6003f008;
    if (address == 0x6000f024 && !audio_model.stuck)
        audio_model.i2s[9] &= ~(1u << 8);
#ifdef S3_AUDIO_SESSION
    /* The guest can sleep or be descheduled between polls. Expose one
     * completed descriptor after a block's worth of guest cycles. The
     * host test below controls retirement and injects starvation itself. */
    if (poll) {
        unsigned now;
        __asm__ volatile ("rsr.ccount %0" : "=a"(now));
        unsigned period = s3_ticks_us * (S3_FRAMES * 1000000u / AUDIO_RATE);
        if (!started || now - audio_model.ticks >= period) {
            audio_model.ticks = now;
            if (started)
                receiving ? capture() : retire();
        }
    }
#else
    if (poll && audio_model.period && ++audio_model.ticks % audio_model.period == 0)
        receiving ? capture() : retire();
#endif
    /* What was written to IN_INT_CLR since. */
    audio_model.dma[2] &= ~audio_model.dma[5];
    audio_model.dma[5] = 0;
    if ((address == 0x6003f060 || address == 0x6003f000) && !started)
        audio_model.tail = 0;
    if (address == 0x600041b8)
        return &audio_model.input;
    if (address >= 0x600c0000)
        return audio_model.sys + (address - 0x600c0000) / 4;
    if (address >= 0x6003f000)
        return audio_model.dma + (address - 0x6003f000) / 4;
    if (address >= 0x6000f000)
        return audio_model.i2s + (address - 0x6000f000) / 4;
    if (address >= 0x60009000)
        return audio_model.mux + ((address - 0x60009004) / 4 - 41);
    if (address >= 0x60004554)
        return audio_model.route + ((address - 0x60004554) / 4 - 41);
    return audio_model.gpio + (address - 0x60004000) / 4;
}
#define REG(addr) (*audio_register(addr))

#ifdef S3_AUDIO_SESSION
unsigned s3_test_blocks(void);
unsigned s3_test_blocks(void)
{
    return audio_model.retired;
}
unsigned s3_test_audible(void);
unsigned s3_test_audible(void)
{
    return audio_model.audible;
}
#endif
