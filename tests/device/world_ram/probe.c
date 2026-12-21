/* World Controller and permission control probe, RAM only. See README.md.
 *
 * Step 1 reads back the permission registers and checks whether a World0
 * read of a region denied to World0 returns the data (no enforcement) or
 * 0 (enforcement, TRM 15.6). Step 2 configures one World1 code region,
 * one World1 data block and a World1 vector table, enters World1, reads
 * an allowed and three forbidden addresses, times null syscalls through
 * the gate, takes a level-1 timer interrupt in World1 and resumes, and
 * ends with an exit syscall. Every register touched is restored before
 * the report. Nothing is locked. */
#include <stddef.h>
#include <stdint.h>
#include "world.h"
#ifdef S3_COLD_BOOT
#include "boot/uart.h"
#include "boot/loader/trial.h"
#define send emit
#else
#include "usb.h"
#define send usb_send
#endif

#define REG(a) (*(volatile uint32_t *)(a))
#define SENS(off) REG(0x600c1000u + (off))
#define WCL(off) REG(WCL_BASE + (off))

enum {
    SPLIT_ID = 0xc4, SPLIT_I0 = 0xc8, SPLIT_I1 = 0xcc, SPLIT_D0 = 0xd0, SPLIT_D1 = 0xd4,
    IRAM_W1 = 0xdc, IRAM_W0 = 0xe0, IRAM_MON1 = 0xe8, IRAM_MON2 = 0xec,
    DRAM_PMS = 0x100, DRAM_MON1 = 0x108, DRAM_MON2 = 0x10c, DRAM_MON3 = 0x110,
    PIF_W1_FIRST = 0x138, PIF_10 = 0x14c, PIF_12 = 0x154, PIF_14 = 0x15c, REGION_W1 = 0x168,
    PIF_MON1 = 0x1a0, PIF_MON2 = 0x1a4, PIF_MON3 = 0x1a8,
    VB_MASK = 0x1bc, VB_SEL = 0x1c0, VB_W1 = 0x1c4,
};
enum { SYS_EXIT, SYS_PING };
enum { PINGS = 1000, IRAM_END = 0x40390000, I_TO_D = 0x6f0000 };

typedef struct {
    uint32_t secret_at, allowed_at, secret_read, allowed_read;
    uint32_t periph_at, periph_read, rom_at, rom_read;
    uint32_t t0, pings, t1, spin_limit, timer_seen, spins, allowed_word;
} w1_box_t;
_Static_assert(sizeof(w1_box_t) <= W1_MESSAGE, "box overlaps the message word");

/* The only RAM World1 may use. */
_Alignas(256) uint8_t w1_data[W1_SIZE];
#define BOX ((volatile w1_box_t *)w1_data)

_Alignas(16) uint32_t w0_save[SAVE_WORDS];
uint32_t w0_launch_context[2];
_Alignas(16) uint8_t w0_gate_stack[W0_GATE_STACK];
uint32_t w0_wcl = WCL_BASE;
static uint32_t secret = 0x5ec2e7a5;
static _Alignas(256) volatile uint32_t denied[64];
static uint32_t fake_wcl[0x180 / 4];

extern char w1_start[], w1_end[], w1_vectors[], w1_probe[];
extern char w0_gate_user[], w0_gate_kernel[], w0_gate_double[], w0_gate_nmi[], w0_gate_debug[];
extern char w0_gate_level2[], w0_gate_level3[], w0_gate_level4[], w0_gate_level5[];
int w1_launch(void *pc, void *sp, void *arg);

static struct {
    unsigned gates[10], pings, timers;
    uint32_t last_cause, last_epc, last_vaddr, entry_cycles;
} seen;

static uint32_t rsr_interrupt(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.interrupt %0" : "=a"(v));
    return v;
}

static void timer_off(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.intenable %0" : "=a"(v));
    v &= ~(1u << 6);
    __asm__ volatile ("wsr.intenable %0; rsr.ccount %0; wsr.ccompare0 %0; rsync" : "+a"(v));
}

/* Called by world.S on World0's stack. Returns 0 to resume World1. */
int gate_c(uint32_t *save)
{
    uint32_t kind = save[SAVE_KIND / 4];
    uint32_t cause = save[SAVE_CAUSE / 4];
    uint32_t now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(now));
    seen.entry_cycles = now - save[SAVE_CCOUNT / 4];
    if (kind < 10)
        seen.gates[kind]++;
    seen.last_cause = cause;
    seen.last_epc = save[SAVE_EPC / 4];
    seen.last_vaddr = save[SAVE_VADDR / 4];
    if (kind != 1 && kind != 2)
        return 1;
    if (cause == 1) { /* SYSCALL, number in a2 */
        if (save[2] != SYS_PING)
            return 1;
        save[SAVE_EPC / 4] += 3;
        seen.pings++;
        return 0;
    }
    if (cause == 4 && (rsr_interrupt() & (1u << 6))) { /* CCOMPARE0 */
        timer_off();
        seen.timers++;
        BOX->timer_seen = 1;
        return 0;
    }
    return 1;
}

static void hex(char *out, uint32_t v)
{
    for (int i = 0; i < 8; ++i)
        out[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
}

static void line(const char *tag, const uint32_t *v, int n)
{
    char text[256];
    int at = 0;
    while (*tag && at < 24)
        text[at++] = *tag++;
    for (int i = 0; i < n && at + 10 < (int)sizeof text; ++i) {
        text[at++] = ' ';
        hex(text + at, v[i]);
        at += 8;
    }
    text[at++] = '\n';
    text[at] = 0;
    send(text);
}

/* The split line register value for an address in SRAM1 (TRM 15.3.2.3):
 * blocks before the line 0, its own block 2, blocks after it 3, and the
 * address bits 15:8. `i` is the IRAM view of the address. */
static uint32_t split(uint32_t i)
{
    static const uint32_t top[7] = {0x4037ffff, 0x4038ffff, 0x4039ffff, 0x403affff,
                                    0x403bffff, 0x403cffff, 0x403dffff};
    uint32_t v = ((i >> 8) & 0xff) << 14;
    int k = 0;
    while (k < 7 && i > top[k])
        ++k;
    for (int j = 0; j < 7; ++j)
        v |= (uint32_t)(j < k ? 0 : j == k ? 2 : 3) << (2 * j);
    return v;
}

static const uint32_t saved_regs[] = {
    SPLIT_ID, SPLIT_I0, SPLIT_I1, SPLIT_D0, SPLIT_D1, IRAM_W1, IRAM_W0, IRAM_MON1, DRAM_PMS,
    DRAM_MON1, PIF_W1_FIRST, PIF_W1_FIRST + 4, PIF_W1_FIRST + 8, PIF_W1_FIRST + 12, PIF_10,
    PIF_12, PIF_14, REGION_W1, PIF_MON1, VB_MASK, VB_SEL, VB_W1,
};
static uint32_t before[sizeof saved_regs / sizeof *saved_regs];

static void keep(void)
{
    for (unsigned i = 0; i < sizeof saved_regs / sizeof *saved_regs; ++i)
        before[i] = SENS(saved_regs[i]);
}

static void put_back(void)
{
    for (unsigned i = sizeof saved_regs / sizeof *saved_regs; i--;)
        SENS(saved_regs[i]) = before[i];
    __asm__ volatile ("memw");
}

static void monitors_on(void)
{
    SENS(IRAM_MON1) = 3;
    SENS(IRAM_MON1) = 2;
    SENS(DRAM_MON1) = 3;
    SENS(DRAM_MON1) = 2;
    SENS(PIF_MON1) = 3;
    SENS(PIF_MON1) = 2;
}

/* Step 1: deny World0 a 256-byte block and read it from World0. */
static void self_deny(void)
{
    denied[0] = 0x5a5a5a5a;
    denied[1] = 0x11111111;
    uint32_t d = (uint32_t)denied + I_TO_D;
    SENS(SPLIT_ID) = split(IRAM_END);
    SENS(SPLIT_D0) = split(d);
    SENS(SPLIT_D1) = split(d + 256);
    monitors_on();
    SENS(DRAM_PMS) = before[8] & ~(3u << 4); /* World0, data region 1: nothing */
    __asm__ volatile ("memw");
    uint32_t r = denied[0];
    denied[1] = 0x22222222;
    __asm__ volatile ("memw");
    uint32_t status = SENS(DRAM_MON2);
    put_back();
    uint32_t after = denied[1];
    uint32_t v[] = {SENS(SPLIT_D0), r, after, status};
    line("#self-deny", v, 4);
}

/* Step 2: one World1 run. */
static void world1(int emulated)
{
    uint32_t vecbase;
    __asm__ volatile ("rsr.vecbase %0" : "=a"(vecbase));
    for (unsigned i = 0; i < W1_SIZE; ++i)
        w1_data[i] = 0;
    BOX->secret_at = (uint32_t)&secret;
    BOX->allowed_at = (uint32_t)&BOX->allowed_word;
    BOX->allowed_word = 0xa110a110;
    BOX->periph_at = 0x60008000;    /* RTC_CNTL, denied to World1 */
    BOX->rom_at = 0x40000400;        /* ROM, denied to World1 here */
    BOX->pings = PINGS;
    BOX->spin_limit = 2000000;

    uint32_t ilo = (uint32_t)w1_start, ihi = (uint32_t)w1_end;
    uint32_t dlo = (uint32_t)w1_data + I_TO_D;
    SENS(SPLIT_ID) = split(IRAM_END);
    SENS(SPLIT_I0) = split(ilo);
    SENS(SPLIT_I1) = split(ihi);
    SENS(SPLIT_D0) = split(dlo);
    SENS(SPLIT_D1) = split(dlo + W1_SIZE);
    SENS(IRAM_W1) = 5u << 3;                              /* instruction region 1: R and X */
    SENS(DRAM_PMS) = 0x0fff | 3u << 24 | 3u << 16;       /* World0 all, World1 data region 1 */
    for (int i = 0; i < 4; ++i)
        SENS(PIF_W1_FIRST + 4 * i) = 0;                    /* no peripheral for World1 */
    SENS(PIF_10) &= 0x3f;
    SENS(PIF_12) &= 0x3f;
    SENS(PIF_14) &= 0x3f;
    SENS(REGION_W1) = 0;
    monitors_on();
    SENS(VB_MASK) = 0;
    SENS(VB_SEL) = 3u << 22 | vecbase >> 10;
    SENS(VB_W1) = (uint32_t)w1_vectors >> 10;

    if (emulated) {
        /* No World Controller in the emulator: route the vectors by hand so
         * the gate code itself still runs, and point it at plain RAM. */
        w0_wcl = (uint32_t)fake_wcl;
        __asm__ volatile ("wsr.vecbase %0; rsync" :: "a"(w1_vectors));
    } else {
        WCL(0x100) = (uint32_t)(w1_data + W1_MESSAGE);
        WCL(0x104) = 3;
#ifdef ENTRY_AT_VECTOR
        /* Variant B: monitor World1's own vectors. Their first instruction,
         * a jump into the gate, already runs in World0. */
        static const uint16_t vector[9] = {0x340, 0x300, 0x3c0, 0x2c0, 0x280,
                                           0x180, 0x1c0, 0x200, 0x240};
        for (int i = 0; i < 9; ++i)
            WCL(4 * i) = (uint32_t)(w1_vectors + vector[i]);
#else
        /* Variant A: monitor the gates. World1's vector jumps into memory
         * World1 may not fetch, so the switch has to come first. */
        char *const gates[] = {w0_gate_user, w0_gate_kernel, w0_gate_double, w0_gate_nmi,
                               w0_gate_debug, w0_gate_level2, w0_gate_level3, w0_gate_level4,
                               w0_gate_level5};
        for (int i = 0; i < 9; ++i)
            WCL(4 * i) = (uint32_t)gates[i];
#endif
        WCL(0x7c) = 0x3fe;
    }
    uint32_t t;
    __asm__ volatile ("rsr.ccount %0" : "=a"(t));
    t += 0x8000;
    __asm__ volatile ("wsr.ccompare0 %0; rsync" :: "a"(t));
    uint32_t on;
    __asm__ volatile ("rsr.intenable %0" : "=a"(on));
    on |= 1u << 6;
    __asm__ volatile ("wsr.intenable %0; rsync" :: "a"(on));

    int kind = w1_launch(w1_probe, w1_data + W1_SIZE, w1_data);

    timer_off();
    if (emulated) {
        __asm__ volatile ("wsr.vecbase %0; rsync" :: "a"(vecbase));
        w0_wcl = WCL_BASE;
    } else {
        WCL(0x7c) = 0;
    }
    uint32_t mon[] = {SENS(IRAM_MON2), SENS(DRAM_MON2), SENS(DRAM_MON3), SENS(PIF_MON2),
                      SENS(PIF_MON3)};
    put_back();
    uint32_t a[] = {(uint32_t)kind, BOX->secret_read, secret, BOX->allowed_read,
                    BOX->periph_read, BOX->rom_read};
    line("#w1-reads", a, 6);
    line("#w1-monitors", mon, 5);
    uint32_t c[] = {seen.pings, BOX->t1 - BOX->t0, (BOX->t1 - BOX->t0) / PINGS, seen.entry_cycles};
    line("#w1-gate", c, 4);
    uint32_t d[] = {seen.timers, BOX->timer_seen, BOX->spins, seen.last_cause, seen.last_epc,
                    seen.last_vaddr};
    line("#w1-timer", d, 6);
    uint32_t g[10];
    for (int i = 0; i < 10; ++i)
        g[i] = seen.gates[i];
    line("#w1-entries", g, 10);
}

void probe(void)
{
#ifdef S3_COLD_BOOT
    s3_confirm_boot();
    const int emulated = 1;
#else
    const int emulated = 0;
#endif
    send("@world-ram\n");
    keep();
    line("#pms-before", before, sizeof before / sizeof *before);
    SENS(VB_W1) = 0x12345;
    uint32_t echo = SENS(VB_W1);
    SENS(VB_W1) = before[21];
    line("#pms-echo", &echo, 1);
    self_deny();
    world1(emulated);
    send("@world-done\n");
}
