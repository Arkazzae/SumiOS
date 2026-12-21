/* The BLE P-256 adapter on the emulated ESP32-S3: the debug key pair of
 * Core Vol 3 Part H 2.3.5.6.1, then the cost of each operation and of
 * the steps the Security Manager takes from ble_poll. Emulator only.
 * QEMU's CCOUNT counts instructions, not chip cycles: the numbers
 * compare code paths, they are not timings for the Cardputer. */
#include "boot/uart.h"
#include "boot/loader/trial.h"
#include "ble/p256.h"
#include <string.h>

static const uint8_t SECRET_A[32] = {
    0x3f, 0x49, 0xf6, 0xd4, 0xa3, 0xc5, 0x5f, 0x38, 0x74, 0xc9, 0xb3, 0xe3, 0xd2, 0x10, 0x3f, 0x50,
    0x4a, 0xff, 0x60, 0x7b, 0xeb, 0x40, 0xb7, 0x99, 0x58, 0x99, 0xb8, 0xa6, 0xcd, 0x3c, 0x1a, 0xbd,
};
static const uint8_t PUBLIC_A[64] = {
    0x20, 0xb0, 0x03, 0xd2, 0xf2, 0x97, 0xbe, 0x2c, 0x5e, 0x2c, 0x83, 0xa7, 0xe9, 0xf9, 0xa5, 0xb9,
    0xef, 0xf4, 0x91, 0x11, 0xac, 0xf4, 0xfd, 0xdb, 0xcc, 0x03, 0x01, 0x48, 0x0e, 0x35, 0x9d, 0xe6,
    0xdc, 0x80, 0x9c, 0x49, 0x65, 0x2a, 0xeb, 0x6d, 0x63, 0x32, 0x9a, 0xbf, 0x5a, 0x52, 0x15, 0x5c,
    0x76, 0x63, 0x45, 0xc2, 0x8f, 0xed, 0x30, 0x24, 0x74, 0x1c, 0x8e, 0xd0, 0x15, 0x89, 0xd2, 0x8b,
};
static const uint8_t SECRET_B[32] = {
    0x55, 0x18, 0x8b, 0x3d, 0x32, 0xf6, 0xbb, 0x9a, 0x90, 0x0a, 0xfc, 0xfb, 0xee, 0xd4, 0xe7, 0x2a,
    0x59, 0xcb, 0x9a, 0xc2, 0xf1, 0x9d, 0x7c, 0xfb, 0x6b, 0x4f, 0xdd, 0x49, 0xf4, 0x7f, 0xc5, 0xfd,
};

static uint32_t cycles(void)
{
    uint32_t c;
    __asm__ volatile("rsr.ccount %0" : "=a"(c));
    return c;
}

static void number(const char *label, uint32_t v, const char *unit)
{
    char text[16];
    unsigned n = sizeof text;
    text[--n] = 0;
    do
        text[--n] = (char)('0' + v % 10);
    while ((v /= 10) && n);
    emit(label);
    emit(text + n);
    emit(unit);
}

static ble_p256_job_t job;

/* One job driven as ble_poll drives it. */
static void stepped(uint32_t *total, uint32_t *longest, uint32_t *steps)
{
    *total = *longest = *steps = 0;
    for (bool done = false; !done; ++*steps) {
        uint32_t start = cycles();
        done = ble_p256_step(&job, BLE_P256_BUDGET);
        uint32_t spent = cycles() - start;
        *total += spent;
        if (spent > *longest)
            *longest = spent;
    }
}

void probe(void)
{
    uint8_t pk_a[64], pk_b[64], x_a[32], x_b[32];
    uint32_t start = cycles();
    bool ok = ble_p256_public(SECRET_A, pk_a);
    uint32_t public_cost = cycles() - start;
    if (!ok || memcmp(pk_a, PUBLIC_A, 64) || !ble_p256_public(SECRET_B, pk_b)) {
        emit("!p256-vector\n");
        return;
    }
    start = cycles();
    ok = ble_p256_valid(pk_b);
    uint32_t valid_cost = cycles() - start;
    start = cycles();
    ok = ok && ble_p256_shared(SECRET_A, pk_b, x_a);
    uint32_t shared_cost = cycles() - start;
    if (!ok || !ble_p256_shared(SECRET_B, pk_a, x_b) || memcmp(x_a, x_b, 32)) {
        emit("!p256-vector\n");
        return;
    }
    emit("@p256-vector\n");
    number("ble-p256: public ", public_cost, " cycles\n");
    number("ble-p256: valid ", valid_cost, " cycles\n");
    number("ble-p256: shared ", shared_cost, " cycles\n");

    uint32_t total, longest, steps, all_steps = 0, worst = 0, sum = 0;
    uint8_t out[64];
    ok = ble_p256_public_start(&job, SECRET_A);
    stepped(&total, &longest, &steps);
    if (!ok || !ble_p256_result(&job, out) || memcmp(out, PUBLIC_A, 64)) {
        emit("!p256-steps\n");
        return;
    }
    all_steps += steps;
    sum += total;
    worst = longest;
    ok = ble_p256_shared_start(&job, SECRET_A, pk_b);
    stepped(&total, &longest, &steps);
    if (!ok || !ble_p256_result(&job, out) || memcmp(out, x_a, 32)) {
        emit("!p256-steps\n");
        return;
    }
    all_steps += steps;
    sum += total;
    if (longest > worst)
        worst = longest;
    number("ble-p256: budget ", BLE_P256_BUDGET, " multiply-adds per poll\n");
    number("ble-p256: key work ", sum, " cycles\n");
    number("ble-p256: polls ", all_steps, "\n");
    number("ble-p256: longest poll ", worst, " cycles\n");
    emit("@p256-cost\n");
    s3_confirm_boot();
    emit("@p256-done\n");
}
