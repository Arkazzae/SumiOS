/* Cardputer ADV SPI3. The display has its own SPI2 controller. */
#include "spi.h"
#include "board/pins.h"
#include "clock.h"
#include <stddef.h>

#define BIT(n) (1u << (n))
#define REG(a) (*(volatile uint32_t *)(a))
#define GPIO(off) REG(0x60004000u + (off))
#define ROUTE(pin) GPIO(0x554u + 4u * (pin))
#define INPUT(signal) GPIO(0x154u + 4u * (signal))
#define MUX(pin) REG(0x60009004u + 4u * (pin))
#define CLOCK_ENABLE REG(0x600c0018u)
#define RESET_ENABLE REG(0x600c0020u)
#define SPI(off) REG(0x60025000u + (off))
#define WORD(i) SPI(0x98u + 4u * (i))
/* The 40 MHz crystal over `pre` times `n`, high for half of it. */
#define DIVIDED(pre, n) (((pre) - 1u) << 18 | ((n) - 1u) << 12 | ((n) / 2u - 1u) << 6 | ((n) - 1u))

enum {
    CS = PIN_CARD_SELECT, MOSI = PIN_CARD_OUT, MISO = PIN_CARD_IN, SCK = PIN_CARD_CLOCK,
    GPIO_OUT = 256, GPIO_OE = BIT(10), FUNCTION = BIT(12) | (2u << 10),
    SPI3_CLOCK = 66, SPI3_Q, SPI3_D, SPI3 = BIT(16), UPDATE = BIT(23), START = BIT(24)
};

/* A card takes 100 to 400 kHz until it is ready. `pre` has 4 bits and `n` has 6: a larger number
 * is cut off without a word, and the clock is too fast for some cards. */
enum { START_PRE = 5, START_N = 20 };
_Static_assert(START_PRE <= 16 && START_N <= 64, "the dividers fit their fields");
_Static_assert(40000 / (START_PRE * START_N) == 400, "a card starts at 400 kHz");

void card_spi_select(bool active)
{
    GPIO(active ? 0x0c : 0x08) = BIT(CS);
}

void card_spi_start(void)
{
    card_spi_select(false);
    ROUTE(CS) = GPIO_OE | GPIO_OUT;
    MUX(CS) = FUNCTION;
    GPIO(0x24) = BIT(CS);
    CLOCK_ENABLE |= SPI3;
    RESET_ENABLE |= SPI3;
    RESET_ENABLE &= ~SPI3;
    SPI(0xe8) = 3; /* XTAL, clock enabled */
    SPI(0x08) = 0;
    SPI(0x0c) = DIVIDED(START_PRE, START_N);
    SPI(0x10) = BIT(28) | BIT(27) | BIT(0); /* Full duplex */
    SPI(0x20) = 0x3f;
    GPIO(0x34) = BIT(MISO - 32);
    ROUTE(MISO) = GPIO_OE | GPIO_OUT;
    MUX(MISO) = FUNCTION | BIT(9) | BIT(8); /* Input and pull-up */
    INPUT(SPI3_Q) = BIT(7) | MISO;
    MUX(MOSI) = MUX(SCK) = FUNCTION;
    ROUTE(MOSI) = GPIO_OE | SPI3_D;
    ROUTE(SCK) = GPIO_OE | SPI3_CLOCK;
    GPIO(0x24) = BIT(MOSI);
    GPIO(0x30) = BIT(SCK - 32);
}

void card_spi_fast(void)
{
    SPI(0x0c) = DIVIDED(1, 2); /* 20 MHz */
}

static uint32_t cycles(void)
{
    uint32_t now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(now));
    return now;
}

static bool completed(unsigned request, uint32_t start)
{
    while (SPI(0) & request)
        if (cycles() - start >= 2000u * s3_ticks_us)
            return false;
    return true;
}

static bool run(unsigned request)
{
    uint32_t start = cycles();
    SPI(0) = request;
    return completed(request, start);
}

static void receive(uint8_t *rx, unsigned n)
{
    unsigned words = n / 4, extra = n % 4;
    for (unsigned i = 0; i < words; ++i) {
        uint32_t word = WORD(i);
        __builtin_memcpy(rx + 4 * i, &word, 4);
    }
    if (extra) {
        uint32_t word = WORD(words);
        for (unsigned j = 0; j < extra; ++j)
            rx[4 * words + j] = word >> (j * 8);
    }
}

bool card_spi_transfer(const uint8_t *tx, uint8_t *rx, unsigned count)
{
    while (count) {
        unsigned n = count < 64 ? count : 64;
        /* SPI registers require word accesses. The buffers can start
         * at any byte, especially after reading a token and a prefix. */
        unsigned words = n / 4, extra = n % 4;
        for (unsigned i = 0; i < words; ++i) {
            uint32_t word = ~0u;
            if (tx)
                __builtin_memcpy(&word, tx + 4 * i, 4);
            WORD(i) = word;
        }
        if (extra) {
            uint32_t word = ~0u;
            if (tx)
                for (unsigned j = 0; j < extra; ++j)
                    ((uint8_t *)&word)[j] = tx[4 * words + j];
            WORD(words) = word;
        }
        SPI(0x1c) = n * 8 - 1;
        if (!run(UPDATE) || !run(START))
            return false;
        if (rx) {
            receive(rx, n);
            rx += n;
        }
        if (tx)
            tx += n;
        count -= n;
    }
    return true;
}

/* While SPI3 clocks in the next 64 bytes, check the bytes already
 * received. SPI3 and the CRC loop never touch the same storage. */
int card_spi_block(uint8_t *dst, unsigned got, unsigned size)
{
    unsigned checked = 0;
    uint16_t crc = 0;
    while (got < size) {
        unsigned n = size - got < 64 ? size - got : 64;
        for (unsigned i = 0; i < (n + 3) / 4; ++i)
            WORD(i) = ~0u;
        SPI(0x1c) = n * 8 - 1;
        if (!run(UPDATE))
            return -1;
        uint32_t start = cycles();
        SPI(0) = START;
        crc = card_crc16(crc, dst + checked, got - checked);
        if (!completed(START, start))
            return -1;
        checked = got;
        receive(dst + got, n);
        got += n;
    }
    return card_crc16(crc, dst + checked, size - checked);
}

void card_spi_stop(void)
{
    card_spi_select(false);
    GPIO(0x28) = BIT(MOSI);
    GPIO(0x34) = BIT(SCK - 32);
    ROUTE(MOSI) = ROUTE(SCK) = GPIO_OE | GPIO_OUT;
    MUX(MISO) = FUNCTION;
    INPUT(SPI3_Q) = 0;
    RESET_ENABLE |= SPI3;
    CLOCK_ENABLE &= ~SPI3;
}
