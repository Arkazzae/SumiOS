/* Cardputer ADV diagnostics after ROM MEM_END. No flash or card writes.
 * The codec stays powered down. Crypto tests use only public fixtures. */
#include "app.h"
#include "battery.h"
#include "bmi270.h"
#include "bus.h"
#include "card/fat.h"
#include "card/sd.h"
#include "clock.h"
#include "es8311.h"
#include "format.h"
#include "i2s.h"
#include "keys.h"
#include "scheduler.h"
#include "usb.h"
#include "vault.h"
#include "sumios/vault.h"
#include <string.h>

enum { BATTERY, MOTION, CARD, TASKS, PER_MS = 40000, BURST = 40 };
static s3_clock_t clock_ms;
static s3_task_t tasks[TASKS];
static s3_battery_t battery;
static bmi270_t motion;
static const bmi270_bus_t bus = {.read = s3_bus_read, .write = s3_bus_write};
static sd_t card;
static fat_volume_t fat;
static uint64_t capacity;
static uint32_t lba;
static uint8_t sector[512];
static int16_t axes[3];
static int charge = S3_NO_BATTERY, status = BMI270_ERROR, volume;
static unsigned failures;
extern volatile unsigned stack_guard[];

static uint32_t cycles(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

static void result(const char *name, int a, int b, int c, bool ok)
{
    char line[64];
    s3_snprintf(line, sizeof line, "service %s %d %d %d %s\n", name, a, b, c, ok ? "ok" : "fail");
    usb_send(line);
    failures += !ok;
}

const char *s3_app_id(void) { return "passwords"; }
bool s3_app_sushi(void) { return false; }

static void vault_probe(void)
{
    uint8_t bytes[64], zero[32] = {0};
    /* Deliberately borrow the SAR ADC in the middle of a battery burst.
     * The ordinary sample task below must still complete 16 new samples. */
    bool ok = s3_battery_step(&battery, -1) == S3_ADC_PENDING &&
              os_entropy(bytes, 32) && !battery.pending && os_entropy(bytes + 32, 32) &&
              memcmp(bytes, bytes + 32, 32);
    vault_wipe(bytes, sizeof bytes);
    result("rng", 2, 32, 0, ok);

    uint8_t block[64] = {'a', 'b', 'c', 128, [63] = 24};
    vault_acquire();
    ok = vault_sha(false, true, bytes, block);
    vault_release();
    ok = ok && !memcmp(bytes, "\xba\x78\x16\xbf\x8f\x01\xcf\xea\x41\x41\x40\xde\x5d\xae\x22\x23"
                              "\xb0\x03\x61\xa3\x96\x17\x7a\x9c\xb4\x10\xff\x61\xf2\x00\x15\xad", 32);
    bool aes = os_seal(zero, zero, zero, 16, bytes) &&
               !memcmp(bytes, "\xce\xa7\x40\x3d\x4d\x60\x6b\x6e\x07\x4e\xc5\xd3\xba\xf3\x9d\x18"
                              "\xd0\xd1\xc8\xa7\x99\x99\x6b\xf0\x26\x5b\x98\xb5\xd4\x8a\xb9\x19", 32);
    bool kdf = os_derive("sample passphrase", zero);
    uint32_t start = cycles();
    s3_vault_step();
    unsigned us = (cycles() - start) / 40;
    kdf = kdf && s3_vault_pending() && os_derived(bytes) == 0;
    s3_vault_close();
    result("vault", ok, aes, us, ok && aes && kdf && os_derived(bytes) == -1);
}

static void sample(void *unused, uint32_t now)
{
    (void)unused;
    int p = s3_battery_step(&battery, -1);
    if (p == S3_ADC_PENDING)
        s3_arm(tasks + BATTERY, now, (cycles() - clock_ms.boundary) / PER_MS +
               s3_battery_delay(&battery), 0);
    else
        charge = p;
}

static void tilt(void *unused, uint32_t now)
{
    (void)unused;
    status = bmi270_step(&motion, &bus, axes);
    if (status >= 0) {
        uint32_t wait = status ? (cycles() - clock_ms.boundary) / PER_MS + 1 + status : 0;
        s3_arm(tasks + MOTION, now, wait, 0);
    }
}

static void mount(void *unused, uint32_t now)
{
    (void)unused;
    if (!capacity) {
        int state = sd_init(&card, now);
        if (state == SD_ERROR)
            return; /* No card is required. */
        if (state == SD_READY)
            capacity = card.sectors;
    } else {
        int state = sd_read(&card, now, lba, sector);
        if (state == SD_ERROR)
            return;
        if (state == SD_READY) {
            int r = fat_mount(&fat, &lba, &capacity, sector);
            if (r != FAT_READ) {
                volume = r == FAT_MATCH ? (fat.wide ? 32 : 16) : -1;
                return;
            }
        }
    }
    s3_arm(tasks + CARD, now, 1, 0);
}

static void dma(bool rx)
{
    unsigned n = 0;
    bool started = rx ? s3_rx_start() : s3_tx_start();
    uint32_t first = cycles();
    while (started && n < BURST && cycles() - first < 500 * PER_MS) {
        int16_t *out;
        const int16_t *in;
        int slot = rx ? s3_rx_take(&in) : s3_tx_take(&out);
        if (slot < 0)
            break;
        if (!slot)
            continue;
        if (rx) {
            s3_rx_release();
        } else {
            memset(out, 0, S3_FRAMES * sizeof *out);
            s3_tx_publish(false);
        }
        ++n;
    }
    unsigned us = (cycles() - first) / 40;
    if (rx)
        s3_rx_stop();
    else
        s3_tx_stop();
    result(rx ? "rx" : "tx", n, us, 0, n == BURST && us > 220000 && us < 245000);
}

void probe(void)
{
    usb_send("@services-ram\n");
    if (s3_clock_mhz(*(volatile unsigned *)0x600c0060, *(volatile unsigned *)0x600c0010) != 40) {
        usb_send("!clock\n");
        return;
    }
    for (unsigned i = 0; i < 16; ++i)
        stack_guard[i] = 0xace0face;
    bool keyboard = s3_keys_init();
    result("keyboard", keyboard, 0, 0, keyboard);
    if (!keyboard) {
        usb_send("@services-failed\n");
        return;
    }
    vault_probe();
    tasks[BATTERY].run = sample;
    tasks[MOTION].run = tilt;
    tasks[CARD].run = mount;
    sd_start(&card, 0);
    for (unsigned i = 0; i < TASKS; ++i)
        s3_arm(tasks + i, 0, 0, 0);
    clock_ms.boundary = cycles();
    unsigned turns = 0;
    for (;;) {
        uint32_t ms = s3_clock_update(&clock_ms, cycles(), PER_MS);
        uint32_t wait = s3_wait(tasks, TASKS, ms);
        if (wait == UINT32_MAX || ms >= 4000)
            break;
        if (!wait) {
            s3_run(tasks, TASKS, NULL, ms);
            ++turns;
        }
    }
    bool block = card.block;
    sd_stop(&card);
    bmi270_stop(&motion, &bus);
    result("scheduler", turns, clock_ms.ms, 0, clock_ms.ms < 4000 && turns > 1);
    unsigned raw = battery.count ? (battery.sum + battery.count / 2) / battery.count : 0;
    result("adc", charge, raw, battery.millivolts, battery.count == 16 && charge >= 0 && charge <= 100);
    result("bmi270", axes[0], axes[1], axes[2], status == BMI270_READY);
    result("sd", block, volume, fat.span, !capacity || volume > 0);
    uint8_t power = 0xfc, read = 0;
    bool muted = s3_bus_write(ES_ADDRESS, ES_POWER, &power, 1) &&
                 s3_bus_read(ES_ADDRESS, ES_POWER, &read, 1) && read == power;
    result("codec", read, 0, 0, muted);
    if (muted) {
        dma(false);
        dma(true);
    }
    bool ok = true;
    for (unsigned i = 0; i < 16; ++i)
        ok &= stack_guard[i] == 0xace0face;
    result("stack", 0, 0, 0, ok);
    usb_send(failures ? "@services-failed\n" : "@services-ok\n");
}
