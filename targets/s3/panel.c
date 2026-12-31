/* Cardputer ADV only. SPI2 writes and a shared data pin for ST7789V2 reads. */
#include "panel.h"
#include "boot/loader/screen.h"
#include "clock.h"
#include "board/backlight.h"

/* Only the host test replaces the registers and the cycle counter. */
#ifdef S3_PANEL_TEST
#include "tests/display_model.h"
#else
#define REG(addr) (*(volatile uint32_t *)(addr))
static inline uint32_t cycles(void)
{
    uint32_t now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(now));
    return now;
}
#endif
#define BIT(n) (1u << (n))
#define GPIO(offset) REG(0x60004000u + (offset))
#define MUX(pin) REG(0x60009004u + 4u * (pin))
#define ROUTE(pin) GPIO(0x554u + 4u * (pin))
#define SPI(offset) REG(0x60024000u + (offset))
#define LEDC(offset) REG(0x60019000u + (offset))
#define CLOCK_ENABLE REG(0x600c0018u)
#define RESET_ENABLE REG(0x600c0020u)

enum {
    RST = 33, DC, SDA, SCK, CS, LIGHT,
    GPIO_OUT = 256, FSPICLK = 101, FSPID = 103, GPIO_OE = BIT(10),
    SPI2 = BIT(6), UPDATE = BIT(23), START = BIT(24),
    WIDTH = 240, HEIGHT = 135, BURST = 32,
};
#define MASK(pin) BIT((pin) - 32)
#define SET GPIO(0x14)
#define CLEAR GPIO(0x18)
#define DRIVE GPIO(0x30)
#define RELEASE GPIO(0x34)
#define INPUTS GPIO(0x40)
#define CMD SPI(0)
#define FIFO(i) SPI(0x98u + 4u * (i))

static void delay_us(uint32_t us)
{
    uint32_t start = cycles();
    while (cycles() - start < s3_ticks_us * us) {}
}

static void pins(void)
{
    /* Preload the latches with CS inactive, reset asserted and light off. */
    SET = MASK(CS);
    CLEAR = MASK(RST) | MASK(DC) | MASK(SDA) | MASK(SCK) | MASK(LIGHT);
    for (unsigned pin = RST; pin <= LIGHT; ++pin) {
        ROUTE(pin) = GPIO_OE | GPIO_OUT;
        MUX(pin) = BIT(12) | (2u << 10) | (pin == SDA ? BIT(9) : 0);
        DRIVE = MASK(pin);
    }
}

void s3_panel_light(uint8_t level)
{
    /* Timer 0 uses the 40 MHz crystal, independent of the CPU clock.
     * The divider has eight fractional bits. Channel duty has four. */
    enum {
        PWM = BIT(11), CHANNEL = 73,
        DIVIDER = (40000000ULL << 8) / (BACKLIGHT_HZ << BACKLIGHT_BITS),
        TIMER = BIT(25) | (DIVIDER << 4) | BACKLIGHT_BITS,
    };
#ifdef S3_BOOT_SCREEN
    /* Once, with the first picture. The loader has only constants and stack. */
    bool ready = false;
#else
    static int last = -1;
    static bool ready;
    if (level == last)
        return;
    last = level;
#endif
    if (level != 0 && level != 255 && !ready) {
        CLOCK_ENABLE |= PWM;
        RESET_ENABLE |= PWM;
        RESET_ENABLE &= ~PWM;
        LEDC(0xd0) = BIT(31) | 3;
        LEDC(0xa0) = TIMER | BIT(23);
        LEDC(0xa0) = TIMER;
        LEDC(0x04) = 0;
        ready = (LEDC(0xa0) & 0x3fffff) == (TIMER & 0x3fffff);
    }
    if (!ready || !level || level == 255) {
        if (level)
            SET = MASK(LIGHT);
        else
            CLEAR = MASK(LIGHT);
        ROUTE(LIGHT) = GPIO_OE | GPIO_OUT;
        return;
    }
    LEDC(0x08) = backlight_duty(level) << 4;
    LEDC(0x0c) = BIT(31) | BIT(30) | BIT(20) | BIT(10);
    LEDC(0x00) = BIT(4) | BIT(2);
    ROUTE(LIGHT) = GPIO_OE | CHANNEL;
}

static void route_spi(void)
{
    ROUTE(SCK) = GPIO_OE | FSPICLK;
    ROUTE(SDA) = GPIO_OE | FSPID;
}

static void spi_init(void)
{
    CLOCK_ENABLE |= SPI2;
    RESET_ENABLE |= SPI2;
    RESET_ENABLE &= ~SPI2;
    SPI(0xe8) = BIT(1) | BIT(0); /* Active, XTAL source */
    SPI(0x08) = 0;               /* MSB first */
    SPI(0x0c) = BIT(12) | 1;    /* N=1, H=0, L=1: XTAL / 2 */
    SPI(0x10) = BIT(27);         /* MOSI only, mode 0 */
    SPI(0x20) = 0x3f;            /* Manual CS */
    route_spi();
}

static bool run(uint32_t request)
{
    uint32_t start = cycles();
    CMD = request;
    while (CMD & request) {
        if (cycles() - start >= 1000u * s3_ticks_us) {
            SET = MASK(CS);
            return false;
        }
    }
    return true;
}

static bool send(unsigned bits)
{
    SPI(0x1c) = bits - 1;
    return run(UPDATE) && run(START);
}

static bool command(uint8_t code, const uint8_t *args, unsigned count)
{
    CLEAR = MASK(DC);
    FIFO(0) = code;
    if (!send(8))
        return false;
    SET = MASK(DC);
    if (!count)
        return true;
    uint32_t word = 0;
    for (unsigned i = 0; i < count; ++i) {
        word |= (uint32_t)args[i] << (8 * (i % 4));
        if (i % 4 == 3 || i + 1 == count) {
            FIFO(i / 4) = word;
            word = 0;
        }
    }
    return send(count * 8);
}

/* Keep the end of the window fixed at the last visible pixel. */
static bool window(unsigned x, unsigned y)
{
    unsigned col = 40 + x, row = 53 + y;
    uint8_t columns[] = {col >> 8, col & 255, 1, 23};
    uint8_t rows[] = {0, row, 0, 187};
    return command(0x2a, columns, sizeof columns) && command(0x2b, rows, sizeof rows);
}

bool s3_panel_init(void)
{
    /* Board voltage and gamma settings.
     * Exchange axes for row-major writes. Window offsets in docs/hardware.md. */
    static const uint8_t setup[] = {
        0xb7, 1, 0x35,
        0xbb, 1, 0x28,
        0xc0, 1, 0x0c,
        0xc2, 2, 0x01, 0xff,
        0xc3, 1, 0x10,
        0xc4, 1, 0x20,
        0xd0, 2, 0xa4, 0xa1,
        0xe0, 14, 0xd0, 0x00, 0x02, 0x07, 0x0a, 0x28, 0x32, 0x44, 0x42, 0x06, 0x0e, 0x12, 0x14, 0x17,
        0xe1, 14, 0xd0, 0x00, 0x02, 0x07, 0x0a, 0x28, 0x31, 0x54, 0x47, 0x0e, 0x1c, 0x17, 0x1b, 0x1e,
        0x3a, 1, 0x55,       /* RGB565 */
        0x36, 1, 0x6c,       /* MX, MV, MH, BGR */
        0xb0, 2, 0, 0xe8,    /* Low byte first */
        0x21, 0,             /* Inversion */
    };
    pins();
    spi_init();
    delay_us(2000);
    SET = MASK(RST);
    delay_us(120000);
    CLEAR = MASK(CS);
    for (unsigned i = 0; i < sizeof setup; i += 2 + setup[i + 1])
        if (!command(setup[i], setup + i + 2, setup[i + 1]))
            return false;
    if (!window(0, 0) || !command(0x11, 0, 0))
        return false;
    delay_us(120000);
    if (!command(0x29, 0, 0))
        return false;
    SET = MASK(CS);
    return true;
}

bool s3_panel_pixels(const uint16_t *pixels, unsigned count)
{
    SPI(0x1c) = BURST * 16 - 1;
    if (!run(UPDATE))
        return false;
    for (unsigned left = count; left;) {
        unsigned n = left < BURST ? left : BURST;
        for (unsigned i = 0; i < n / 2; ++i) {
            FIFO(i) = pixels[0] | ((uint32_t)pixels[1] << 16);
            pixels += 2;
        }
        if (!(n == BURST ? run(START) : send(n * 16)))
            return false;
        left -= n;
    }
    return true;
}

bool s3_panel_draw(const uint16_t *pixels)
{
    _Static_assert(WIDTH * HEIGHT % 2 == 0, "Whole pixel pairs required");
    if (!pixels)
        return false;
    CLEAR = MASK(CS);
    if (!command(0x2c, 0, 0) || !s3_panel_pixels(pixels, WIDTH * HEIGHT))
        return false;
    SET = MASK(CS);
    return true;
}

bool s3_panel_rows(unsigned y, unsigned rows, const uint16_t *pixels)
{
    if (!pixels || y >= HEIGHT || !rows || rows > HEIGHT - y)
        return false;
    CLEAR = MASK(CS);
    if (!window(0, y) || !command(0x2c, 0, 0) || !s3_panel_pixels(pixels, WIDTH * rows) ||
        !window(0, 0))
        return false;
    SET = MASK(CS);
    return true;
}

uint32_t s3_panel_register(uint8_t code, unsigned clocks)
{
    /* ST7789V2 section 8.4.3. Release SDA before the last falling edge
     * of the command. The first response bit is shifted on that edge. */
    ROUTE(SCK) = GPIO_OE | GPIO_OUT;
    ROUTE(SDA) = GPIO_OE | GPIO_OUT;
    CLEAR = MASK(DC) | MASK(CS);
    for (unsigned bit = 128; bit; bit >>= 1) {
        if (code & bit)
            SET = MASK(SDA);
        else
            CLEAR = MASK(SDA);
        delay_us(1);
        SET = MASK(SCK);
        delay_us(1);
        if (bit == 1) {
            RELEASE = MASK(SDA);
            SET = MASK(DC);
        }
        CLEAR = MASK(SCK);
    }
    uint32_t value = 0;
    while (clocks--) {
        delay_us(1);
        SET = MASK(SCK);
        delay_us(1);
        value = (value << 1) | !!(INPUTS & MASK(SDA));
        CLEAR = MASK(SCK);
    }
    SET = MASK(CS);
    delay_us(1);
    route_spi();
    DRIVE = MASK(SDA);
    return value;
}

uint32_t s3_panel_probe(void)
{
    uint32_t id = s3_panel_register(0x04, 25) & 0xffffffu;
    return id == 0xffffffu ? 0 : id;
}

uint8_t s3_panel_madctl(void)
{
    return (uint8_t)s3_panel_register(0x0b, 8);
}

bool s3_panel_resume(void)
{
    uint32_t hint = S3_PANEL_HANDOFF;
    S3_PANEL_HANDOFF = 0;
    if (hint != S3_PANEL_LIT)
        return false;
    spi_init();
    return s3_panel_madctl() == 0x6c;
}

bool s3_panel_read(unsigned x, unsigned y, uint32_t *raw)
{
    if (!raw || x >= WIDTH || y >= HEIGHT)
        return false;
    CLEAR = MASK(CS);
    if (!window(x, y))
        return false;
    SET = MASK(CS);
    uint32_t value = s3_panel_register(0x2e, 32);
    CLEAR = MASK(CS);
    if (!window(0, 0))
        return false;
    SET = MASK(CS);
    *raw = value & 0xffffffu;
    return true;
}

void s3_panel_bus(void)
{
    spi_init();
}

bool s3_panel_command(uint8_t code, const uint8_t *args, unsigned count)
{
    return command(code, args, count);
}
