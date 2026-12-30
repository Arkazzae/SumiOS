/* What the two CPUs may not do at the same time (vendor/across.c), with a
 * real thread for each. CPU0 is the test's own and uses flash.c with a ROM of
 * this test's. CPU1 fetches its code from flash, masks its interrupts, uses
 * the analog bus, hangs or faults, and a signal puts it into reset wherever it
 * is. Neither may find the other where it must not be.
 *
 * The time that vx_hold() waits runs slowly here, so that a busy host does not
 * look like a CPU1 that hangs. */
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../vendor/kernel.h"
#include "test.h"
#define S3_VENDOR_ON 1

/* ---- The registers */

static _Atomic uint32_t cells[8];
static const uint32_t names[8] = {0x600c0034, 0x60026018, 0x6000883c, 0x60008904, 0x600c0018, 0x600c0020};

static _Atomic uint32_t *cell(uint32_t at)
{
    for (unsigned i = 0; i < 8; ++i)
        if (names[i] == at)
            return &cells[i];
    abort();
}

#define REG(address) (*cell(address))
#define BARRIER() atomic_thread_fence(memory_order_seq_cst)
#include "../vendor/across.c"

/* ---- CPU1 */

enum { WORKS, DEAF, LATE, FAULTS, FAULTS_STANDING, WANTS_THE_BUS,
       CALIBRATES, HANGS_THERE, DEAF_THERE, FAULTS_THERE, WANTS_THE_BUS_THERE };    /* there: as its radio turns on */
static pthread_t cpu1;
static sigjmp_buf boot;
static _Atomic int does, in_reset, go, asked_level_5, halted, standing;
static _Atomic bool off_i, off_d, fetching;
static atomic_uint wrong, fetches, stood, slow = 200;
static _Atomic bool tone, next_tone, heard;    /* the last by CPU0 */
static atomic_uint longer;                     /* tones in which CPU1 stood */
static unsigned masked, handler, shared;       /* CPU1's; the last is under the bus */
static __thread bool is_cpu1;
vp_fault_t vp_fault;

uint32_t vk_port_cycles(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(((uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec) * 240 / 1000 / slow);
}

/* An instruction from flash. */
static void fetch(void)
{
    atomic_store(&fetching, true);
    if (off_i || off_d)
        ++wrong;
    ++fetches;
    atomic_store(&fetching, false);
}

/* waiti 15 in RAM */
static void halt(void)
{
    halted = 1;
    for (;;)
        sched_yield();
}

static void interrupts(void)
{
    if (!is_cpu1 || masked || handler || !REG(VP_STILL))
        return;
    handler = 1;
    if (does == FAULTS_STANDING)        /* a fault below vx_stand() */
        standing = 1;
    ++stood;
    longer += tone;
    vx_stand();
    standing = 0;
    handler = 0;
    fetch();
}

void vk_enter(void) { ++masked; }
void vk_leave(void)
{
    if (!--masked)
        interrupts();
}

static void work(unsigned n)
{
    fetch();
    interrupts();
    if (n % 3 == 0) {                   /* a critical section, one inside the other */
        vk_enter();
        fetch();
        vk_enter();
        fetch();
        vk_leave();
        fetch();
        vk_leave();
    }
    if (n % 5 == 0) {                   /* an interrupt of the driver's own */
        handler = 1;
        fetch();
        fetch();
        handler = 0;
        interrupts();
    }
    if (n % 7 == 0) {                   /* commands on the bus */
        vx_bus_enter();
        fetch();
        unsigned before = shared;
        vx_bus_enter();
        fetch();
        vx_bus_leave();
        shared = before + 1;
        vx_bus_leave();
    }
}

/* As vo_port_phy() does it (radio.c). */
static void turn_on(void)
{
    while (!next_tone)
        interrupts();
    next_tone = false;
    vx_radio(VX_RADIO_TURNS);
    if (does == WANTS_THE_BUS_THERE) {
        tone = true;
        while (get(&x.bus) != CPU0)
            sched_yield();
    }
    vx_bus_enter();
    vx_bus_leave();
    tone = true;
    if (does == DEAF_THERE)
        vk_enter();
    if (does == FAULTS_THERE) {
        vp_fault.kind = VP_EXCEPTION;
        halt();
    }
    for (unsigned left = 200; left || does == HANGS_THERE || does == DEAF_THERE; left -= heard && left) {
        fetch();
        vx_bus_enter();
        fetch();
        vx_bus_leave();
        interrupts();
    }
    tone = false;
    vx_radio(VX_RADIO_ON);
}

static void *body(void *unused)
{
    (void)unused;
    is_cpu1 = true;
    if (sigsetjmp(boot, 1))
        halted = standing = 0;
    masked = handler = 0;
    in_reset = 1;
    while (!go)
        sched_yield();
    in_reset = 0;
    for (unsigned n = 1;; ++n) {
        if (does == DEAF) {
            vk_enter();                 /* and never leaves */
            for (;;)
                fetch();
        } else if (does == LATE) {
            vk_enter();
            for (uint32_t from = vk_port_cycles(); vk_port_cycles() - from < VX_PATIENCE / 3;)
                fetch();
            vk_leave();
        } else if (does == FAULTS) {
            vk_enter();                 /* asked, and it faults before it answers */
            while (!REG(VP_STILL))
                fetch();
            vp_fault.kind = VP_EXCEPTION;
            halt();
        } else if (does == WANTS_THE_BUS) {
            vx_bus_enter();
            fetch();
            vx_bus_leave();
        } else if (does >= CALIBRATES) {
            turn_on();
        }
        work(n);
    }
    return NULL;                        /* never: gcc asks for it */
}

/* The reset, and an interrupt of level 5: above every mask, and it does not
 * come back. */
static void on_reset(int unused)
{
    (void)unused;
    siglongjmp(boot, 1);
}

static void on_level_5(int unused)
{
    (void)unused;
    asked_level_5 = 1;
    halt();
}

void vp_stop(void)
{
    go = 0;
    do {
        pthread_kill(cpu1, SIGUSR1);
        for (unsigned i = 0; i < 100 && !in_reset; ++i)
            usleep(100);
    } while (!in_reset);
    fetching = false;
    REG(VP_STILL) = 0;
    vx_cpu1(false);
}

static void start(int what)
{
    vp_stop();
    vp_fault.kind = 0;
    memset(&vx_facts, 0, sizeof vx_facts);
    slow = 200;
    does = what;
    tone = next_tone = heard = false;
    longer = 0;
    vx_cpu1(true);
    go = 1;
    while (in_reset)
        sched_yield();
}

/* ---- CPU0: flash.c above a ROM that looks at CPU1 */

static unsigned erased, wrote, was_read;

static void alone(void)
{
    CHECK(off_i && off_d);
    for (unsigned i = 0; i < 50; ++i)
        if (atomic_load(&fetching))
            ++wrong;
}

uint32_t disable_i(void);
uint32_t disable_d(void);
void enable_i(uint32_t autoload);
void enable_d(uint32_t autoload);
uint32_t disable_i(void)
{
    off_i = true;
    if (atomic_load(&fetching))
        ++wrong;
    return 1;
}
uint32_t disable_d(void)
{
    off_d = true;
    return 2;
}
void enable_i(uint32_t autoload)
{
    CHECK_EQ(autoload, 1);
    off_i = false;
}
void enable_d(uint32_t autoload)
{
    CHECK_EQ(autoload, 2);
    off_d = false;
}
int rom_read(uint32_t address, uint32_t *data, int32_t size);
int rom_write(uint32_t address, const uint32_t *data, int32_t size);
int rom_erase_sector(uint32_t sector);
int rom_read(uint32_t address, uint32_t *data, int32_t size)
{
    (void)address, (void)data, (void)size;
    alone();
    ++was_read;
    return 0;
}
int rom_write(uint32_t address, const uint32_t *data, int32_t size)
{
    (void)address, (void)data, (void)size;
    alone();
    ++wrote;
    return 0;
}
int rom_erase_sector(uint32_t sector)
{
    (void)sector;
    alone();
    if (does == FAULTS_STANDING && standing) {
        pthread_kill(cpu1, SIGUSR2);
        while (!halted)
            sched_yield();
        vp_fault.kind = VP_EXCEPTION;
    }
    ++erased;
    return 0;
}

#include "../flash.c"

static void transfers(unsigned n)
{
    unsigned writes = wrote, reads = was_read;
    /* transfer_allowed() wants an address in data RAM. Nothing reads there. */
    void *data = (void *)(uintptr_t)0x3fc92000;
    CHECK(s3_flash_erase(S3_SECTOR * (1 + n % 4)));
    CHECK(s3_flash_program(S3_SECTOR, data, S3_PAGE));
    CHECK(s3_flash_read(S3_SECTOR, data, 64));
    CHECK_EQ(wrote, writes + 1);
    CHECK_EQ(was_read, reads + 1);
}

static void while_it_works(void)
{
    start(WORKS);
    unsigned moved = 0;
    for (unsigned n = 0; n < 4000; ++n) {
        unsigned before = fetches;
        transfers(n);
        if (n % 4 == 0)                 /* it does go on in between */
            for (unsigned i = 0; i < 100000 && fetches == before; ++i)
                sched_yield();
        moved += fetches != before;
    }
    CHECK(moved >= 1000);
    CHECK(stood >= 1000);
    CHECK_EQ(vx_facts.holds, 12000);
    CHECK_EQ(vx_facts.lost, 0);
    CHECK(vx_facts.answer > 0);
    CHECK_EQ(REG(VP_STILL), 0);         /* else CPU1 would never leave its interrupt */

    vx_hold();                          /* one inside the other */
    transfers(0);
    unsigned before = fetches;
    usleep(2000);
    CHECK_EQ(fetches, before);          /* it still stands */
    vx_release();
    CHECK_EQ(vx_facts.holds, 12001);
    CHECK(!vp_fault.kind);
}

static void in_reset_or_gone(void)
{
    vp_stop();
    memset(&vx_facts, 0, sizeof vx_facts);
    transfers(1);
    CHECK_EQ(vx_facts.holds, 0);        /* it is not asked at all */
    CHECK_EQ(REG(VP_STILL), 0);

    /* It masks its interrupts for good. */
    start(DEAF);
    slow = 1;
    REG(0x60026018) = 0;
    unsigned before = erased;
    CHECK(s3_flash_erase(S3_SECTOR));
    CHECK_EQ(erased, before + 1);       /* the write goes on without it */
    CHECK_EQ(vx_facts.lost, 1);
    CHECK_EQ(vp_fault.kind, VP_DEAF);
    CHECK_EQ(REG(0x60026018), 0x2a1f);  /* and its modem is silent */
    CHECK(in_reset);
    CHECK(vx_facts.answer >= VX_PATIENCE);
    transfers(2);                       /* no second wait */
    CHECK_EQ(vx_facts.lost, 1);
    CHECK_EQ(vx_facts.holds, 1);
    start(WORKS);                       /* a new driver answers again */
    transfers(3);
    CHECK_EQ(vx_facts.lost, 0);

    /* It masks them for long, but not for that long. */
    start(LATE);
    slow = 40;
    CHECK(s3_flash_erase(S3_SECTOR) && s3_flash_erase(S3_SECTOR));
    CHECK_EQ(vx_facts.lost, 0);
    CHECK(!vp_fault.kind);
}

static void faults(void)
{
    start(FAULTS);
    transfers(0);
    CHECK_EQ(vp_fault.kind, VP_EXCEPTION);      /* its own, not VP_DEAF */
    CHECK_EQ(vx_facts.lost, 0);
    transfers(1);
    CHECK_EQ(vx_facts.lost, 0);

    start(FAULTS_STANDING);
    for (unsigned n = 0; n < 1000 && !halted; ++n)
        transfers(n);
    CHECK(halted);
    CHECK_EQ(vp_fault.kind, VP_EXCEPTION);
    transfers(1);
    CHECK_EQ(vx_facts.lost, 0);

    /* CPU0 asks where it is (vp_ask) while it stands for the flash. */
    start(WORKS);
    vx_hold();
    asked_level_5 = 0;
    pthread_kill(cpu1, SIGUSR2);
    while (!halted)
        sched_yield();
    CHECK(asked_level_5);
    vx_cpu1(false);                     /* as vp_ask() does */
    vx_release();
    uint32_t holds = vx_facts.holds;
    transfers(2);
    CHECK_EQ(vx_facts.holds, holds);
    CHECK_EQ(vx_facts.lost, 0);
    start(WORKS);
    transfers(3);
    CHECK(vx_facts.holds == 3 && !vx_facts.lost);
}

static void bus(void)
{
    start(WORKS);
    unsigned mine = 0, first = shared;
    for (unsigned n = 0; n < 20000; ++n) {
        if (!vx_bus_try(n % 2 ? 200 : 0))
            continue;
        CHECK_EQ(x.bus, CPU0);
        unsigned before = shared;
        if (n % 3 == 0) {
            CHECK(vx_bus_try(0));       /* takes nest */
            vx_bus_give();
            CHECK_EQ(x.bus, CPU0);
        }
        if (n % 50 == 0)
            sched_yield();
        CHECK_EQ(shared, before);
        shared = before + 1;
        ++mine;
        vx_bus_give();
        if (n % 100 == 0)
            transfers(n);
    }
    CHECK(mine > 100);
    CHECK_EQ(vx_facts.lost, 0);
    vp_stop();
    CHECK(shared - first > mine);       /* the other had it too */

    /* CPU1 keeps it: CPU0 gives up after the time it gave. */
    memset(&vx_facts, 0, sizeof vx_facts);
    x.bus = CPU1;
    x.depth = 2;
    slow = 1;
    uint32_t from = vk_port_cycles();
    CHECK(!vx_bus_try(24000));
    CHECK(vk_port_cycles() - from >= 24000);
    CHECK_EQ(vx_facts.missed, 1);
    vx_cpu1(false);                     /* a reset takes it from CPU1 */
    CHECK_EQ(x.depth, 0);               /* or the next driver would not take it */
    CHECK(vx_bus_try(0));
    vx_cpu1(false);                     /* and not from CPU0 */
    CHECK_EQ(x.bus, CPU0);
    vx_bus_give();

    /* Each would wait for the other, if CPU1 did not answer there. */
    start(WANTS_THE_BUS);
    for (unsigned n = 0; n < 50; ++n) {
        while (!vx_bus_try(1000)) {}
        usleep(200);
        transfers(n);
        CHECK_EQ(x.bus, CPU0);
        vx_bus_give();
    }
    CHECK_EQ(vx_facts.lost, 0);
    while (!vx_facts.bus)               /* it does get it in the end */
        sched_yield();

    /* Its reset anywhere, also with the bus. */
    for (unsigned n = 0; n < 300; ++n) {
        start(n % 2 ? WORKS : WANTS_THE_BUS);
        for (unsigned i = 0; i < n % 7 * 20; ++i)
            sched_yield();
        vp_stop();
        CHECK(vx_bus_try(0));
        vx_bus_give();
        CHECK_EQ(x.bus, NOBODY);
    }
}

/* The next calibration begins, and CPU0 comes in the middle of it. */
static void calibration(int what)
{
    if (does != what || in_reset)
        start(what);
    heard = false;
    next_tone = true;
    while (!tone)
        sched_yield();
    heard = true;
}

static void turns(void)
{
    /* It hangs, and would still answer: the flash waits once, not each time. */
    calibration(HANGS_THERE);
    slow = 20;
    uint32_t from = vk_port_cycles();
    vx_hold();
    CHECK(vk_port_cycles() - from >= TURN);
    CHECK_EQ(x.stands, x.asked);
    vx_release();
    slow = 200;
    from = vk_port_cycles();
    transfers(0);
    transfers(1);
    CHECK(vk_port_cycles() - from < TURN);
    CHECK_EQ(vx_facts.holds, 7);
    CHECK_EQ(vx_facts.lost, 0);

    /* Every other one is waited for, also after that. */
    for (unsigned n = 0; n < 500; ++n) {
        calibration(CALIBRATES);
        transfers(n);
        CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_ON);
    }
    CHECK_EQ(longer, 0);
    CHECK_EQ(vx_facts.holds, 1500);
    CHECK_EQ(vx_facts.lost, 0);

    /* CPU1 was asked before its radio turned, and stands: who has it already
     * does not wait for it. */
    start(WORKS);
    vx_hold();
    uint32_t radio = x.radio;
    x.radio = (radio | VX_RADIO) + 1 + VX_RADIO_TURNS;
    from = vk_port_cycles();
    transfers(0);
    CHECK(vk_port_cycles() - from < TURN);
    x.radio = radio;
    vx_release();

    /* A fault in the calibration, or CPU1 back in its reset. */
    calibration(FAULTS_THERE);
    from = vk_port_cycles();
    transfers(0);
    CHECK(vk_port_cycles() - from < TURN);
    CHECK_EQ(vx_facts.lost, 0);
    vp_stop();
    transfers(1);
    CHECK(vk_port_cycles() - from < TURN);

    /* CPU1 waits for a bus that CPU0 keeps, against the rule. Both go on. */
    calibration(WANTS_THE_BUS_THERE);
    CHECK(vx_bus_try(0));
    slow = 20;
    transfers(2);
    CHECK_EQ(vx_facts.lost, 0);
    vx_bus_give();
    while ((vx_radio_state() & VX_RADIO) != VX_RADIO_ON)
        sched_yield();

    /* It hangs behind its mask: given up after both times, and the radio with it. */
    calibration(DEAF_THERE);
    slow = 2;
    CHECK(s3_flash_erase(S3_SECTOR));
    CHECK_EQ(vx_facts.lost, 1);
    CHECK_EQ(vp_fault.kind, VP_DEAF);
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_OFF);
    slow = 200;
    from = vk_port_cycles();
    transfers(3);
    CHECK(vk_port_cycles() - from < TURN);
}

static void clocks(void)
{
    vp_stop();
    REG(0x600c0018) = 5;
    REG(0x600c0020) = ~0u;
    REG(0x60008904) = REG(0x6000883c) = 0;
    vx_cpu1(true);
    CHECK_EQ(REG(0x600c0018), 5 | 1u << 28);
    CHECK_EQ(REG(0x600c0020), ~(1u << 28));
    CHECK_EQ(REG(0x60008904), 7u << 29);
    vx_radio(VX_RADIO_ON);
    vx_converters(VX_PHY, true);
    vx_converters(VX_BATTERY, true);
    vx_cpu1(false);                     /* what it had is no longer needed */
    CHECK_EQ(vx_radio_state() & VX_RADIO, VX_RADIO_OFF);
    CHECK_EQ(REG(0x6000883c), 3u << 29);
    vx_converters(VX_BATTERY, false);
    CHECK_EQ(REG(0x6000883c), 0);
}

int main(void)
{
    alarm(120);                         /* a deadlock */
    struct sigaction a = {.sa_handler = on_reset};
    sigemptyset(&a.sa_mask);
    sigaction(SIGUSR1, &a, NULL);
    a.sa_handler = on_level_5;
    sigaction(SIGUSR2, &a, NULL);
    if (pthread_create(&cpu1, NULL, body, NULL))
        abort();
    while (!in_reset)
        sched_yield();
    while_it_works();
    in_reset_or_gone();
    faults();
    bus();
    turns();
    clocks();
    vp_stop();
    CHECK_EQ(wrong, 0);
    TEST_END();
}
