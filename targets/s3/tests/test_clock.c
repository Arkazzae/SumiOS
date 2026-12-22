/* The clock start against a model of the clock, PLL and regulator
 * registers. The model fails the test on every step that would be wrong on
 * the chip at that moment, so the order counts and not only the end. */
#include "test.h"
#include <stdint.h>
#include <string.h>

#define S3_CLOCK_SWITCH
#define S3_CLOCK_MODEL
static uint32_t rd(uint32_t address);
static void wr(uint32_t address, uint32_t value);
static void wait_us(unsigned us);
#include "../clock.c"

unsigned s3_ticks_us;

/* Bits 19:12 are the chip's own: the crystal is 40 MHz. */
enum { XTAL = 0xa8000, RESET = XTAL | 1, DOWNLOAD = XTAL, EMULATOR = XTAL | 0x401 };

static struct {
    uint32_t sysclk, period, options, conf, gate, enable, answer;
    uint8_t reg[256][16];       /* analog blocks */
    unsigned us, writes;        /* time and all register writes */
    unsigned lock_at, done_at;  /* when the PLL locks, and when its calibration is over */
    unsigned bus_dead;          /* block that never answers */
    bool deaf;                  /* clock registers ignore writes: the emulator */
    bool no_done, no_lock, ranged;
    bool stray_source;          /* the source ends up as neither */
} m;

static bool pll_source(void)
{
    return (m.sysclk & 0xc00) == 0x400;
}

static bool pll_set(void)
{
    const uint8_t *r = m.reg[0x66];
    return r[2] == 0x50 && r[3] == 8 && r[4] == 0x6b && !(r[5] & 0x77) && r[6] == 0x73 &&
           (r[9] & 3) == 3 && (m.period & 4);
}

static bool pll_done(void)
{
    return !m.no_done && m.us >= m.done_at;
}

static bool pll_locked(void)
{
    return pll_set() && !m.no_lock && m.us >= m.lock_at;
}

static uint8_t analog(unsigned block, unsigned reg)
{
    if (block == 0x66 && reg == 8)
        return (uint8_t)((pll_locked() ? 0x80 : 0) | (m.us >= m.lock_at ? 0x40 : 0) | (m.ranged ? 0x20 : 0) | 3);
    return m.reg[block][reg];
}

static uint32_t rd(uint32_t address)
{
    switch (address) {
    case 0x600C0060: return m.sysclk;
    case 0x600C0010: return m.period;
    case 0x60008000: return m.options;
    case 0x6000E000: return m.answer;
    case 0x6000E040: return (m.conf & ~(1u << 24)) | (uint32_t)pll_done() << 24;
    case 0x6000E044: return m.gate;
    case 0x6000E048: return m.enable;
    }
    printf("read of %08x\n", (unsigned)address);
    CHECK(!"an address the clock start has no business with");
    return 0;
}

static void bus(uint32_t word)
{
    unsigned block = word & 255, reg = word >> 8 & 255;
    CHECK(word & 1u << 26);
    CHECK_EQ(m.enable & 0x1fe00, 0x1fe00);
    CHECK(block == 0x66 && reg < 16);
    reg &= 15;
    if (block == m.bus_dead) {
        m.answer = word | 1u << 25;
        return;
    }
    if (word & 1u << 24) {
        CHECK(!pll_source());           /* never under a running CPU */
        CHECK(reg != 8);
        CHECK(m.conf & 8);              /* calibration open, not held */
        CHECK(!(m.conf & 4));
        CHECK(!(m.options & 0x540));    /* and powered */
        m.reg[block][reg] = (uint8_t)(word >> 16);
        m.lock_at = m.us + 100;
        m.done_at = m.us + 130;
        m.answer = word & ~(1u << 25);
        return;
    }
    CHECK_EQ(~m.gate, 1u << 17);
    m.answer = (word & 0xffff) | (uint32_t)analog(block, reg) << 16;
}

static void wr(uint32_t address, uint32_t value)
{
    m.writes++;
    switch (address) {
    case 0x600C0060:
        CHECK_EQ(value >> 12, m.sysclk >> 12);
        if (m.deaf)
            return;
        if ((value & 0xc00) == 0x400 && !pll_source()) {
            /* The CPU is about to depend on all of this. */
            CHECK(pll_locked());
            CHECK(pll_done());
            CHECK_EQ(m.conf & 12, 4);
            CHECK_EQ(m.period & 3, 0);
            CHECK(!(value & 0x3ff));
            if (m.stray_source)
                value |= 0xc00;
        }
        m.sysclk = value;
        return;
    case 0x600C0010:
        CHECK_EQ(value & ~7u, m.period & ~7u);
        CHECK(!pll_source());
        m.period = value;
        return;
    case 0x60008000:
        CHECK_EQ(value & ~0x540u, m.options & ~0x540u);
        CHECK(!(value & 0x540));
        m.options = value;
        return;
    case 0x6000E000:
        bus(value);
        return;
    case 0x6000E040:
        CHECK_EQ((value ^ m.conf) & ~(1u << 24 | 12), 0);
        CHECK((value & 12) != 12);      /* open or held, never both */
        if (value & 4)
            CHECK(pll_locked() && pll_done());
        m.conf = value;
        return;
    case 0x6000E044:
        m.gate = value;
        return;
    case 0x6000E048:
        m.enable = value;
        return;
    }
    printf("write to %08x\n", (unsigned)address);
    CHECK(!"an address the clock start has no business with");
}

static void wait_us(unsigned us)
{
    CHECK(!pll_source());               /* it counts 40 cycles a microsecond */
    m.us += us;
}

/* A chip after power-on, with PLL settings of its own that nobody wrote. */
static void chip(uint32_t sysclk, uint32_t period)
{
    memset(&m, 0, sizeof m);
    m.sysclk = sysclk;
    m.period = period;
    m.options = 0x1c008000;
    m.conf = 0x2000e408;
    m.gate = 0x1234;
    m.enable = 0x20005;
    memset(m.reg[0x66], 0x88, 16);
    m.reg[0x66][5] = 0xdd;
}

/* What runs when the switch did not work out: the crystal, undivided. */
static void safe(void)
{
    CHECK_EQ(m.sysclk, DOWNLOAD);
    CHECK(!(m.options & 0x540));
    CHECK_EQ(m.gate, 0x1234);
    CHECK_EQ(m.enable, 0x20005);
}

/* Every state a reset can leave, and a second call. */
static void starts(void)
{
    static const uint32_t from[][2] = {
        {RESET, 0xc}, {DOWNLOAD, 0xc}, {XTAL | 1, 8}, {XTAL | 3, 0xc}, {XTAL | 0x400, 0xc},
        {XTAL | 0x401, 0xd}, {XTAL | 0x401, 8}, {XTAL | 0x800, 0xc}, {XTAL | 0x801, 0xe},
    };
    for (unsigned i = 0; i < sizeof from / sizeof *from; i++) {
        chip(from[i][0], from[i][1]);
        /* Forced off by whoever ran before. */
        m.options |= i & 1 ? 0x540 : 0;
        CHECK_EQ(s3_clock_start(), 80);
        CHECK_EQ(m.sysclk, XTAL | 0x400);
        CHECK_EQ(m.period & 7, 4);
        CHECK_EQ(m.period & 8, from[i][1] & 8);
        CHECK_EQ(m.gate, 0x1234);
        CHECK_EQ(m.enable, 0x20005);
        CHECK_EQ(m.reg[0x66][5], 0x88);
        CHECK(m.us < 500);
        CHECK_EQ(s3_clock_start(), 80);
    }
}

static void failures(void)
{
    chip(RESET, 0xc);
    m.no_done = true;
    CHECK_EQ(s3_clock_start(), 40);
    safe();
    CHECK_EQ(m.conf & 12, 8);           /* as a reset leaves it */
    CHECK(m.us >= 1000 && m.us < 3000);

    chip(RESET, 0xc);
    m.no_lock = true;
    CHECK_EQ(s3_clock_start(), 40);
    safe();
    CHECK_EQ(m.conf & 12, 8);
    CHECK(m.us >= 1000 && m.us < 3000);

    chip(XTAL | 0x401, 0xc);            /* it ran from the PLL and cannot go back to it */
    m.ranged = true;
    CHECK_EQ(s3_clock_start(), 40);
    safe();

    chip(RESET, 0xc);
    m.bus_dead = 0x66;
    CHECK_EQ(s3_clock_start(), 40);
    safe();

    chip(RESET, 0xc);
    m.stray_source = true;
    CHECK_EQ(s3_clock_start(), 40);
    safe();
}

/* It says PLL and 80 MHz and ignores writes. Nothing else may be touched,
 * and above all nothing waited for. */
static void emulator(void)
{
    chip(EMULATOR, 0);
    m.deaf = true;
    CHECK_EQ(s3_clock_start(), 80);
    CHECK_EQ(m.writes, 2);
    CHECK_EQ(m.us, 0);
}

/* The rescue leaves the PLL alone, whatever ran before. */
static void rescue(void)
{
    static const uint32_t from[][2] = {
        {RESET, 0xc}, {DOWNLOAD, 0xc}, {XTAL | 0x400, 6}, {XTAL | 0x400, 5}, {XTAL | 0x801, 0xc},
    };
    for (unsigned i = 0; i < sizeof from / sizeof *from; i++) {
        chip(from[i][0], from[i][1]);
        CHECK_EQ(start(true), 40);
        safe();
        CHECK_EQ(m.writes, 2);
        CHECK_EQ(m.period, from[i][1]);
    }
    chip(EMULATOR, 0);
    m.deaf = true;
    CHECK_EQ(start(true), 80);
}

/* probe() stops the system at "!clock" when it gets 0. The register pair
 * itself says 0 after a boot from flash, so it must not decide alone. */
static void decision(void)
{
    CHECK_EQ(s3_clock_mhz(RESET, 0xc), 0);
    char line[256];
    unsigned calls = 0, looks = 0;
    FILE *f = fopen("targets/s3/runtime.c", "r");
    CHECK(f);
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        calls += strstr(line, "mhz = s3_clock_start();") != NULL;
        looks += strstr(line, "s3_clock_mhz") != NULL;
    }
    fclose(f);
    CHECK_EQ(calls, 1);
    CHECK_EQ(looks, 0);
}

int main(void)
{
    starts();
    failures();
    emulator();
    rescue();
    decision();
    TEST_END();
}
