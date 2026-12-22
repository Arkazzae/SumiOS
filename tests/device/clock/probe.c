/* CPU clock probe, RAM only. See README.md.
 *
 * It prints what the chip was left with before it changes anything, runs the
 * product's clock start, measures the clocks against two others, computes for
 * a minute at full speed and goes back to the crystal. Nothing is written to
 * flash or eFuse. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "clock.c"
#include "boot/loader/sha256.h"
#ifdef S3_COLD_BOOT
/* In the emulator, for the program flow and the lines only. */
#include "boot/uart.h"
#include "boot/loader/trial.h"
#define usb_send emit
static void s3_ram_progress(void) {}
#else
#include "usb.h"
#endif

unsigned s3_ticks_us = 40;

enum {
    SYSTIMER = 0x60023000u,     /* 16 MHz from the crystal, whatever the CPU does */
    TIMER = 0x6001F000u,        /* TIMG0 timer 0, set to count the APB clock */
    FRAME = 0x60038024u,        /* the host's frame number, one a millisecond */
    WORK = 64 * 1024,
#ifdef S3_COLD_BOOT
    LOOP_MS = 5000,
#else
    LOOP_MS = 60000,
#endif
    /* No wait is without an end. Cycles, over a second at 240 MHz. */
    GIVE_UP = 300000000,
};

/* --- Output, as in ../ram_map ------------------------------------------ */

static char text[384];
static unsigned used, lines;

static void add(const char *s)
{
    while (*s && used < sizeof text - 2)
        text[used++] = *s++;
}

static void hex(uint32_t v, int digits)
{
    char out[9];
    for (int i = 0; i < digits; ++i)
        out[i] = "0123456789abcdef"[(v >> (4 * (digits - 1 - i))) & 15];
    out[digits] = 0;
    add(out);
}

static void begin(const char *tag, const char *at)
{
    used = 0;
    add("#");
    hex(lines++, 2);
    add(" ");
    add(tag);
    if (at) {
        add(" at=");
        add(at);
    }
}

static void num(const char *key, uint32_t value)
{
    add(" ");
    add(key);
    add("=");
    hex(value, 8);
}

static void end(void)
{
    text[used++] = '\n';
    text[used] = 0;
    usb_send(text);
}

/* --- Three clocks ------------------------------------------------------ */

static uint32_t ccount(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

static uint32_t crystal_ticks(void)
{
    wr(SYSTIMER + 4, 1u << 30);
    for (unsigned i = 0; i < 1000 && !(rd(SYSTIMER + 4) & 1u << 29); ++i) {}
    return rd(SYSTIMER + 0x44);
}

static uint32_t apb_ticks(void)
{
    wr(TIMER + 12, 1u << 31);
    for (unsigned i = 0; i < 1000 && rd(TIMER + 12) >> 31; ++i) {}
    return rd(TIMER + 4);
}

/* The CPU and APB clocks in kilohertz, over 200 ms of the crystal's timer. */
static void rate(const char *at)
{
    /* Count up, divide by 2 (the least there is), from the APB clock. */
    wr(TIMER, 1u << 31 | 1u << 30 | 2u << 13);
    uint32_t x0 = crystal_ticks(), c0 = ccount(), a0 = apb_ticks();
    while (crystal_ticks() - x0 < 200 * 16000 && ccount() - c0 < GIVE_UP) {}
    uint32_t x1 = crystal_ticks(), c1 = ccount(), a1 = apb_ticks();
    begin("rate", at);
    num("ticks", x1 - x0);
    num("cpu", c1 - c0);
    num("apb", (a1 - a0) * 2);
    end();
    wr(TIMER, 0);
}

/* The same against the host's frames, which no clock of ours can move. */
static void frames(const char *at)
{
    uint32_t c0 = ccount(), first = rd(FRAME) & 0x7ff, last;
    while ((last = rd(FRAME) & 0x7ff) == first && ccount() - c0 < GIVE_UP / 100) {}
    uint32_t x0 = crystal_ticks(), seen = 0;
    c0 = ccount();
    while (seen < 1000 && ccount() - c0 < GIVE_UP) {
        uint32_t f = rd(FRAME) & 0x7ff;
        seen += (f - last) & 0x7ff;
        last = f;
    }
    uint32_t c1 = ccount(), x1 = crystal_ticks();
    begin("frames", at);
    num("seen", seen);
    num("cpu", c1 - c0);
    num("ticks", x1 - x0);
    end();
}

/* --- State ------------------------------------------------------------- */

/* Only reads. The bus needs its gate and enable words, which go back. */
static void block(const char *tag, const char *at, unsigned id, unsigned count)
{
    uint32_t open = rd(ANALOG_GATE), enable = rd(ANALOG_ENABLE);
    begin(tag, at);
    for (unsigned i = 0; i < count; ++i) {
        char key[3] = {'r', "0123456789abcdef"[i], 0};
        wr(ANALOG_GATE, ~gate(id));
        int v = command(id | i << 8);
        num(key, (uint32_t)v);
    }
    end();
    wr(ANALOG_GATE, open);
    wr(ANALOG_ENABLE, enable);
}

static void state(const char *at)
{
    begin("clock", at);
    num("sysclk", rd(SYSCLK));
    num("period", rd(CPU_PERIOD));
    num("options", rd(RTC_OPTIONS));
    num("conf", rd(ANALOG_CONF));
    num("gate", rd(ANALOG_GATE));
    num("enable", rd(ANALOG_ENABLE));
    num("slaves", rd(RTC_DATE));
    num("rtc", rd(0x60008074));
    num("regulator", rd(0x60008084));
    end();
    block("pll", at, PLL, 11);
    block("supply", at, REGULATORS, 15);
    block("bandgap", at, BAND_GAP, 9);
}

/* Read only. The words around these fields are not printed. */
static void record(void)
{
    uint32_t k = rd(0x60007054), v = rd(0x60007058);
    begin("efuse", NULL);
    num("major", rd(0x6000706C) & 3);
    num("minor", rd(0x60007050) >> 24 & 7);
    num("rtcstep", k >> 13 & 127);
    num("digstep", k >> 20 & 127);
    num("rtc20", (k >> 27 | v << 5) & 255);
    num("dig20", v >> 3 & 255);
    num("tested", v >> 11 & 31);
    num("bandgap", trim());
    num("codes", codes());
    end();
}

/* A write must be seen to arrive, and on this board the codes are there
 * already. One less of each is what lower speeds use anyway. */
static void lower(void)
{
    uint32_t open = rd(ANALOG_GATE), enable = rd(ANALOG_ENABLE);
    unsigned want = codes();
    int rtc = get(REGULATORS, RTC_CODE), digital = get(REGULATORS, DIGITAL_CODE);
    bool same = want && rtc >= 0 && digital >= 0 && (rtc & 31) == (int)(want >> 8) &&
                (digital & 31) == (int)(want & 31);
    bool good = same && set(REGULATORS, DIGITAL_CODE, 31, (want & 31) - 1) &&
                set(REGULATORS, RTC_CODE, 31, (want >> 8) - 1);
    begin("lower", NULL);
    num("done", same);
    num("good", good);
    num("rtc", (uint32_t)get(REGULATORS, RTC_CODE));
    num("digital", (uint32_t)get(REGULATORS, DIGITAL_CODE));
    end();
    wr(ANALOG_GATE, open);
    wr(ANALOG_ENABLE, enable);
}

/* --- Work with a known answer ------------------------------------------ */

static uint32_t memory[WORK / 4];

/* Every word of a pattern through the memory and SHA-256, results.py has
 * the digest from elsewhere. Its first word stands for it. */
static uint32_t work(uint32_t seed, uint8_t digest[32])
{
    uint32_t x = seed;
    for (unsigned i = 0; i < WORK / 4; ++i) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        memory[i] = x;
    }
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    s3_sha256_add(&hash, memory, sizeof memory);
    s3_sha256_end(&hash, digest);
    uint32_t first;
    memcpy(&first, digest, 4);
    return first;
}

static const uint32_t seeds[2] = {0x13579bdf, 0xeca86420};
static uint8_t wanted[2][32];

static void answers(void)
{
    for (unsigned i = 0; i < 2; ++i) {
        work(seeds[i], wanted[i]);
        begin("answer", NULL);
        num("seed", seeds[i]);
        for (unsigned j = 0; j < 8; ++j) {
            char key[3] = {'d', (char)('0' + j), 0};
            uint32_t v = 0;
            for (unsigned b = 0; b < 4; ++b)
                v = v << 8 | wanted[i][4 * j + b];
            num(key, v);
        }
        end();
    }
}

static void loop(void)
{
    uint32_t start = crystal_ticks(), said = 0, rounds = 0, bad = 0, least = ~0u, most = 0;
    for (;;) {
        uint8_t digest[32];
        uint32_t before = ccount();
        work(seeds[rounds & 1], digest);
        uint32_t took = ccount() - before;
        bad += memcmp(digest, wanted[rounds & 1], 32) != 0;
        ++rounds;
        least = took < least ? took : least;
        most = took > most ? took : most;
        uint32_t ms = (crystal_ticks() - start) / 16000;
        s3_ram_progress();
        if (ms < said + 5000 && rounds < 20000)
            continue;
        said += 5000;
        uint32_t open = rd(ANALOG_GATE), enable = rd(ANALOG_ENABLE);
        int pll_state = get(PLL, PLL_STATE);
        wr(ANALOG_GATE, open);
        wr(ANALOG_ENABLE, enable);
        begin("loop", NULL);
        num("ms", ms);
        num("rounds", rounds);
        num("bad", bad);
        num("least", least);
        num("most", most);
        num("pll", (uint32_t)pll_state);
        end();
        if (said >= LOOP_MS || rounds >= 20000)
            return;
    }
}

void probe(void)
{
#ifdef S3_COLD_BOOT
    s3_confirm_boot();
#endif
    usb_send("\n@clock\n");
    /* As it was left, before anything is changed. */
    begin("chip", NULL);
#ifdef S3_CLOCK_KEEP_BAND_GAP
    num("trims", 0);
#else
    num("trims", 1);
#endif
    num("reset", rd(0x60008038) & 63);
    num("systimer", rd(SYSTIMER));
    num("mhz", now());
    end();
    state("start");
    record();

    rate("start");
    frames("start");
    answers();
    lower();

    uint32_t before = crystal_ticks();
    unsigned mhz = s3_clock_start();
    s3_ticks_us = mhz;
    uint32_t took = crystal_ticks() - before;
    begin("switch", NULL);
    num("mhz", mhz);
    num("ticks", took);
    end();
    state("fast");
    rate("fast");
    frames("fast");

    before = crystal_ticks();
    uint32_t cycles = ccount();
    mhz = s3_clock_start();
    cycles = ccount() - cycles;
    begin("again", NULL);
    num("mhz", mhz);
    num("ticks", crystal_ticks() - before);
    num("cycles", cycles);
    end();
#ifndef S3_COLD_BOOT
    if (mhz == 240)
#endif
        loop();
    state("after");
    rate("after");

    bool slow = crystal();
    s3_ticks_us = now() ? now() : 40;
    begin("back", NULL);
    num("good", slow);
    num("mhz", now());
    end();
    rate("back");
    frames("back");
    state("back");

    used = 0;
    add("@done");
    num("lines", lines);
    end();
    for (;;)
        s3_ram_progress();
}
