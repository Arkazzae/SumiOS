/* Cardputer ADV battery divider on GPIO10. Leave the RTC pad floating
 * between bursts. Yield both ADCs before sampling internal noise. */
#include "battery.h"
#include "board/pins.h"
#include "lipo.h"
#include <stdbool.h>
#include <stddef.h>

_Static_assert(PIN_BATTERY == 10, "check ADC1 channel and RTC pad");
enum { CHANNEL = 9, SAMPLES = 16, POLLS = 4, SETTLE = POLLS + 1 };

#ifdef S3_ADC_TEST
#include "tests/adc_model.h"
#else
#define ADC_REG(addr) (*(volatile uint32_t *)(uintptr_t)(addr))
extern void rom_analog_write(uint8_t, uint8_t, uint8_t, uint8_t, uint8_t, uint8_t);
extern uint8_t rom_analog_read(uint8_t, uint8_t, uint8_t, uint8_t, uint8_t);
#endif

#define SAR(off) ADC_REG(0x60008800u + (off))
#define APB_CLOCK ADC_REG(0x600c0018u)
#define APB_RESET ADC_REG(0x600c0020u)
#define RTC_PAD10 ADC_REG(0x600084acu)
#define RTC_OE_CLEAR ADC_REG(0x60008414u)
#define ANA_MASK ADC_REG(0x6000e044u)
#define ANA_ENABLE ADC_REG(0x6000e048u)
#define ADC_CLOCK (1u << 28)
#define DONE (1u << 16)
#define START (1u << 17)
#define DISCONNECTED ((1u << 31) | (1u << 18))
#define CONTROL (DISCONNECTED | (1u << (19 + CHANNEL)))

static bool trim(uint8_t reg, uint8_t high, uint8_t low, uint8_t value)
{
    /* The on-chip analogue bus is separate from the keyboard's I2C bus. */
    rom_analog_write(0x69, 1, reg, high, low, value);
    return rom_analog_read(0x69, 1, reg, high, low) == value;
}

static s3_battery_t *active;

static void stop(s3_battery_t *b)
{
    SAR(0x0c) = DISCONNECTED;
    SAR(0x3c) = b->power;
    SAR(0x104) = b->gates;
    APB_RESET = (APB_RESET & ~ADC_CLOCK) | b->reset;
    APB_CLOCK = (APB_CLOCK & ~ADC_CLOCK) | b->clocks;
    b->pending = 0;
    active = NULL;
}

void s3_battery_yield(void)
{
    if (active)
        stop(active);
}

static bool begin(s3_battery_t *b)
{
    /* S3 eFuse block 2, version 1. The 12 dB trim is a cumulative code.
     * Its second calibration point is the digital reading at 850 mV. */
    uint32_t lo = ADC_REG(0x6000706cu);
    if ((lo & 3) != 1)
        return false;
    uint32_t hi = ADC_REG(0x60007070u);
    unsigned initial = 2010 + ((lo >> 21) & 255) + (((lo >> 29) | (hi << 3)) & 63)
                       + ((hi >> 3) & 63) + ((hi >> 9) & 63);
    unsigned reference = 900 + ((ADC_REG(0x60007078u) >> 1) & 255);
    b->gain = (850u << 16) / reference;
    b->sum = b->count = 0;
    b->clocks = APB_CLOCK & ADC_CLOCK;
    b->reset = APB_RESET & ADC_CLOCK;
    APB_CLOCK |= ADC_CLOCK;
    APB_RESET &= ~ADC_CLOCK;
    b->gates = SAR(0x104);
    SAR(0x104) |= 3u << 30; /* RTC IOMUX and SAR. */
    RTC_OE_CLEAR = 1u << (10 + PIN_BATTERY);
    RTC_PAD10 = (RTC_PAD10 & ~((3u << 27) | (3u << 17) | (1u << 13))) | (1u << 19);
    b->power = SAR(0x3c);
    SAR(0x3c) |= 3u << 29;
    SAR(0) = (SAR(0) & ~((1u << 28) | (255u << 19) | 255u)) | (1u << 18) | 1;
    SAR(0x10) &= ~(1u << 31); /* RTC single shot. */
    SAR(0x0c) = DISCONNECTED;
    SAR(0x14) |= 3u << (CHANNEL * 2);
    uint32_t mask = ANA_MASK, enable = ANA_ENABLE;
    ANA_MASK = mask & ~(1u << 18);
    ANA_ENABLE = enable | (1u << 16);
    bool ok = trim(2, 2, 0, 2) && trim(2, 6, 4, 4) &&
              trim(1, 3, 0, initial >> 8) && trim(0, 7, 0, initial & 255);
    ANA_ENABLE = enable;
    ANA_MASK = mask;
    if (!ok)
        stop(b);
    return ok;
}

static int voltage(unsigned raw, uint32_t gain)
{
    /* ADC1 12 dB response, in millivolts at the pad. Apply the S3
     * production correction before undoing the board's 1:2 divider.
     * Bound the argument before forming the fourth power. */
    uint64_t v = (raw * gain) >> 16;
    if (v < 1000 || v > 2500)
        return 0;
    int mv = (int)v + (int)(v * 644334888647536ULL / 10000000000000000ULL)
             - (int)(v*v * 1297891447611ULL / 10000000000000000ULL)
             + (int)(v*v*v * 70769718ULL / 1000000000000000ULL)
             - (int)(v*v*v*v * 13515ULL / 1000000000000000ULL);
    return 2 * mv;
}

unsigned s3_battery_delay(const s3_battery_t *b)
{
    /* R8 || R12 = 50 kOhm, C10 = 100 nF. Allow five time constants
     * with no selected ADC input before each conversion. */
    return b->pending == SETTLE ? 25 : 1;
}

int s3_battery_step(s3_battery_t *b, int shown)
{
    if (!b->pending) {
        b->millivolts = 0;
        if (!begin(b))
            return S3_NO_BATTERY;
        active = b;
    } else if (b->pending == SETTLE) {
        SAR(0x0c) = CONTROL;
        SAR(0x0c) = CONTROL | START;
        b->pending = POLLS;
        return S3_ADC_PENDING;
    } else {
        uint32_t data = SAR(0x0c);
        if (!(data & DONE) && --b->pending)
            return S3_ADC_PENDING;
        /* Leaving the attenuator connected loads the divider even
         * with START low. Deselect it while the external pad recovers. */
        SAR(0x0c) = DISCONNECTED;
        unsigned raw = data & 65535;
        if (!(data & DONE) || !raw || raw >= 4095) {
            stop(b);
            return S3_NO_BATTERY;
        }
        b->sum += raw;
        if (++b->count == SAMPLES) {
            stop(b);
            b->millivolts = voltage((b->sum + SAMPLES / 2) / SAMPLES, b->gain);
            if (!b->millivolts)
                return S3_NO_BATTERY;
            int reading = lipo_percent(b->millivolts);
            return shown < 0 ? reading : lipo_steady(shown, reading);
        }
    }
    b->pending = SETTLE;
    return S3_ADC_PENDING;
}
