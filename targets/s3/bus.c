/* Cardputer ADV control bus on GPIO8/9. One complete register transaction
 * per call, so clients can share it between cooperative scheduling turns. */
#include "bus.h"
#include "clock.h"
#include "board/pins.h"

enum {
    G0 = 1u << PIN_BUTTON, INT_N = 1u << PIN_KEYBOARD_EVENT,
    SDA = 1u << PIN_I2C_DATA, SCL = 1u << PIN_I2C_CLOCK,
};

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
    const unsigned pins[] = {PIN_BUTTON, PIN_I2C_DATA, PIN_I2C_CLOCK, PIN_KEYBOARD_EVENT};
    for (unsigned i = 0; i < 4; i++) {
        unsigned n = pins[i];
        GPIO(0x74 + 4 * n) = (n == PIN_I2C_DATA || n == PIN_I2C_CLOCK) ? 1u << 2 : 0; /* Open drain. */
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

/* Unsigned differences also work across CCOUNT wrap. */
static void delay_half(void)
{
    uint32_t start = cycles();
    while (cycles() - start < 5u * s3_ticks_us)
        ;
}

static bool raise_clock(void)
{
    release(SCL);
    uint32_t start = cycles();
    while (!(inputs() & SCL))
        if (cycles() - start >= 100u * s3_ticks_us)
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

/* Clock a bit and sample SDA. A released line lets the peripheral send data or ACK. */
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

void s3_bus_init(void)
{
    setup_pins();
}

bool s3_bus_key_pending(void)
{
    return !(inputs() & INT_N);
}

bool s3_bus_button(void)
{
    return !(inputs() & G0);
}

static bool select_register(uint8_t address, uint8_t reg)
{
    return send_byte(address << 1) && send_byte(reg);
}

bool s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count)
{
    if (address >= 128 || !data || !count || count > S3_BUS_MAX || !start_bus())
        return false;
    bool ok = select_register(address, reg);
    for (size_t i = 0; ok && i < count; ++i)
        ok = send_byte(data[i]);
    return stop_bus() && ok;
}

bool s3_bus_read(uint8_t address, uint8_t reg, uint8_t *data, size_t count)
{
    if (address >= 128 || !data || !count || count > S3_BUS_MAX || !start_bus())
        return false;
    bool ok = select_register(address, reg) && start_bus() && send_byte((address << 1) | 1);
    for (size_t i = 0; ok && i < count; ++i) {
        uint8_t value = 0;
        for (unsigned j = 0; ok && j < 8; ++j) {
            int bit = bit_io(true);
            ok = bit >= 0;
            value = (uint8_t)(value * 2 + bit);
        }
        bool last = i + 1 == count;
        ok = ok && bit_io(last) == last; /* ACK each byte except the last. */
        if (ok)
            data[i] = value;
    }
    return stop_bus() && ok;
}
