#include "keys.h"

#include <stdint.h>

enum {
    ADDRESS = 0x34,
    CFG = 0x01,
    INT_STAT = 0x02,
    KEY_EVENT_A = 0x04,
    KP_GPIO_1 = 0x1d,
    KP_GPIO_2 = 0x1e,
    FIFO_DEPTH = 10,
};

enum { G0 = 1u, SDA = 1u << 8, SCL = 1u << 9, INT_N = 1u << 11 };

#ifndef S3_KEYS_TEST
#define REG(addr) (*(volatile uint32_t *)(uintptr_t)(addr))
#define GPIO(offset) REG(0x60004000u + (offset))

/* Keep output latches at zero. Only enable the driver to pull a line low. */
static void release(unsigned mask)
{
    GPIO(0x28) = mask;
}

static void low(unsigned mask)
{
    GPIO(0x24) = mask;
}

static unsigned inputs(void)
{
    return GPIO(0x3c);
}

static void setup_pins(void)
{
    release(G0 | SDA | SCL | INT_N);
    GPIO(0x0c) = SDA | SCL;
    const unsigned pins[] = {0, 8, 9, 11};
    for (unsigned i = 0; i < 4; i++) {
        unsigned n = pins[i];
        GPIO(0x74 + 4 * n) = (n == 8 || n == 9) ? 1u << 2 : 0; /* Open drain. */
        GPIO(0x554 + 4 * n) = 256 | (1u << 10); /* GPIO output and enable. */
        /* Function 1, normal drive, input enabled. Bus and INT have external pulls. */
        REG(0x60009004u + 4 * n) = (1u << 12) | (2u << 10) | (1u << 9) | (n ? 0 : 1u << 8);
    }
}

static uint32_t cycles(void)
{
    uint32_t value;
    __asm__ volatile("rsr.ccount %0" : "=a"(value));
    return value;
}
#endif

/* 40 MHz after ROM download. Unsigned differences also work across CCOUNT wrap. */
static void delay_half(void)
{
    uint32_t start = cycles();
    while (cycles() - start < 200)
        ;
}

static bool raise_clock(void)
{
    release(SCL);
    uint32_t start = cycles();
    while (!(inputs() & SCL))
        if (cycles() - start >= 4000)
            return false;
    delay_half();
    return true;
}

static bool start_bus(void)
{
    release(SDA);
    delay_half();
    if (!raise_clock() || !(inputs() & SDA))
        return false;
    low(SDA);
    delay_half();
    low(SCL);
    return true;
}

static bool stop_bus(void)
{
    low(SDA);
    delay_half();
    bool ok = raise_clock();
    release(SDA);
    delay_half();
    return ok && (inputs() & (SDA | SCL)) == (SDA | SCL);
}

/* Clock a bit and sample SDA. A released line lets the TCA8418 send data or ACK. */
static int bit_io(bool released)
{
    if (released)
        release(SDA);
    else
        low(SDA);
    delay_half();
    if (!raise_clock())
        return -1;
    int bit = !!(inputs() & SDA);
    low(SCL);
    return bit;
}

static bool send_byte(unsigned value)
{
    for (unsigned bit = 128; bit; bit >>= 1)
        if (bit_io(value & bit) != !!(value & bit))
            return false;
    return bit_io(true) == 0;
}

static bool put(unsigned reg, unsigned value)
{
    if (!start_bus())
        return false;
    bool ok = send_byte(ADDRESS << 1) && send_byte(reg) && send_byte(value);
    return stop_bus() && ok;
}

/* Return -1 on failure. Zero is a valid register value. */
static int get(unsigned reg)
{
    if (!start_bus())
        return -1;
    bool ok = send_byte(ADDRESS << 1) && send_byte(reg) && start_bus() &&
              send_byte((ADDRESS << 1) | 1);
    int value = 0;
    for (unsigned i = 0; ok && i < 8; i++) {
        int bit = bit_io(true);
        ok = bit >= 0;
        value = value * 2 + bit;
    }
    ok = ok && bit_io(true) == 1; /* NACK the final byte. */
    return stop_bus() && ok ? value : -1;
}

static bool shift, fn;

bool s3_keys_init(void)
{
    shift = fn = false;
    setup_pins();
    if (!put(KP_GPIO_1, 0x7f) || !put(KP_GPIO_2, 0xff) || !put(CFG, 0x11) ||
        get(KP_GPIO_1) != 0x7f || get(KP_GPIO_2) != 0xff || get(CFG) != 0x11)
        return false;

    for (unsigned i = 0; i < FIFO_DEPTH; i++) {
        int event = get(KEY_EVENT_A);
        if (event < 0)
            return false;
        if (!event)
            break;
    }
    return put(INT_STAT, 0x1f);
}

/* TCA rows select pairs of columns on the physical keyboard. */
static int decode(int event, bool typing)
{
    if (event <= 0 || event > 255)
        return 0;
    unsigned n = (event & 127u) - 1;
    unsigned row = n / 10, col = n % 10;
    if (row >= 7 || col >= 8)
        return 0;
    unsigned key = col % 4 * 14 + row * 2 + col / 4;
    bool down = event & 128;
    if (key == 28)
        fn = down;
    if (key == 29)
        shift = down;
    if (!down)
        return 0;

    static const char plain[57] = "`1234567890-=\b"
                                  "\tqwertyuiop[]\\"
                                  "\0\0asdfghjkl;'\r"
                                  "\0\0\0zxcvbnm,./ ";
    static const char upper[57] = "~!@#$%^&*()_+\b"
                                  "\tQWERTYUIOP{}|"
                                  "\0\0ASDFGHJKL:\"\r"
                                  "\0\0\0ZXCVBNM<>? ";
    if (key == 0 && !fn)
        return S3_KEY_ESC;
    if (key == 13 && fn)
        return 127;
    if (!typing || fn) {
        switch (key) {
        case 39: return S3_KEY_UP;
        case 52: return S3_KEY_LEFT;
        case 53: return S3_KEY_DOWN;
        case 54: return S3_KEY_RIGHT;
        }
    }
    return shift ? upper[key] : plain[key];
}

int s3_key_typing(bool typing)
{
    if (inputs() & INT_N)
        return 0;
    int event = get(KEY_EVENT_A);
    if (event == 0)
        put(INT_STAT, 0x1f);
    return decode(event, typing);
}

int s3_key(void)
{
    return s3_key_typing(false);
}

bool s3_button(void)
{
    return !(inputs() & G0);
}
