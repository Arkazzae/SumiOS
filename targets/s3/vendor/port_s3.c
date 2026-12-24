#include "port_s3.h"
#include "across.h"
#include "kernel.h"
#include "osi.h"
#include <string.h>

#define REG(address) (*(volatile uint32_t *)(address))
#define GET(name) ({ uint32_t v; __asm__ volatile ("rsr." #name " %0" : "=a"(v)); v; })
#define ROUTE(source) (0x600c2800 + 4 * (source))    /* on CPU1 */
#define SET(name, value) __asm__ volatile ("wsr." #name " %0\n\trsync" :: "a"((uint32_t)(value)) : "memory")

enum { TICK = 6, SOFT = 7, HANDLERS = 19 };
enum { ASKED = 26, ASKING = 82 };       /* level 5, and the source that CPU0 raises */
enum { STILL = 18, STILLING = 80 };     /* level 1, likewise */
/* A match closer than this could pass before CCOMPARE0 is written. */
enum { SOONEST = 200 };

vp_fault_t vp_fault;
uint32_t vp_unheard, vp_counts[HANDLERS];
const uint32_t *vp_under;               /* not NULL inside an interrupt */
vp_shot_t *vp_shot;                     /* port_s3.S: where to write */
static struct {
    void (*fn)(void *arg);
    void *arg;
} handler[HANDLERS];
static void (*begin)(void);

void vp_entry(void);
__attribute__((noreturn)) void vp_halt(void);

/* ---- Under the kernel, on CPU1 */

uint32_t vk_port_mask(void)
{
    uint32_t old;
    __asm__ volatile ("rsil %0, 3" : "=a"(old) :: "memory");
    return old;
}

void vk_port_unmask(uint32_t old) { SET(ps, old); }
bool vk_port_inside(void) { return vp_under; }
void vk_port_pend(void) { SET(intset, 1u << SOFT); }
uint32_t vk_port_cycles(void) { return GET(ccount); }
void vk_port_idle(void) { __asm__ volatile ("waiti 0" ::: "memory"); }

void vk_port_alarm(uint32_t cycles)
{
    uint32_t at = GET(ccount) + (cycles < SOONEST ? SOONEST : cycles);
    SET(ccompare0, at);
}

/* As if somebody had called vk_task_main with call4 and been interrupted
 * before its first instruction. */
void vk_port_prepare(vk_task_t *t)
{
    uint32_t top = (uint32_t)(uintptr_t)t->stack + t->size - 32;
    uint32_t *frame = (uint32_t *)(uintptr_t)(top - 16 - VP_FRAME);
    memset(frame, 0, VP_FRAME);
    frame[VP_A(1) / 4] = top;
    frame[VP_A(4) / 4] = 1u << 30;      /* the way back of a call4, to nowhere */
    frame[VP_PS / 4] = 0x50030;         /* WOE, one call4, UM, EXCM */
    frame[VP_PC / 4] = (uint32_t)(uintptr_t)vk_task_main;
    t->sp = frame;
}

void vk_port_broken(const vk_task_t *t)
{
    vp_fault.task = t->name;
    vp_fault.sp = (uint32_t)(uintptr_t)t->sp;
    vp_fault.kind = VP_STACK;
    vp_halt();
}

/* From port_s3.S on the handlers' stack. Returns the frame to go on with. */
void *vp_dispatch(void *sp)
{
    vp_under = sp;
    for (;;) {
        uint32_t now = GET(interrupt) & GET(intenable);
        if (now & 1u << TICK) {
            ++vp_counts[TICK];
            SET(ccompare0, GET(ccompare0));     /* takes the request back */
            vk_alarm();
        } else if (now & VP_LINES) {
            unsigned n = (unsigned)__builtin_ctz(now & VP_LINES);
            ++vp_counts[n];
            if (handler[n].fn) {
                handler[n].fn(handler[n].arg);
            } else {                            /* It would come for ever. */
                SET(intenable, GET(intenable) & ~(1u << n));
                ++vp_unheard;
            }
        } else if (now & 1u << SOFT) {
            ++vp_counts[SOFT];
            SET(intclear, 1u << SOFT);
            sp = vk_switch(sp);
        } else if (now & 1u << STILL) {         /* Last: what else is due goes first. */
            ++vp_counts[STILL];
            vx_stand();
        } else {
            break;
        }
    }
    vp_under = NULL;
    return sp;
}

/* ---- Under the library's table, on CPU1 */

bool vo_port_route(uint32_t source, uint32_t number)
{
    if (number >= HANDLERS || !(VP_LINES >> number & 1) || source > 98)
        return false;
    REG(ROUTE(source)) = number;
    return true;
}

bool vo_port_handler(uint32_t number, void (*fn)(void *), void *arg)
{
    if (number >= HANDLERS || !(VP_LINES >> number & 1))
        return false;
    vk_enter();
    handler[number].fn = fn;
    handler[number].arg = arg;
    vk_leave();
    return true;
}

void vo_port_interrupts(uint32_t on, uint32_t off)
{
    vk_enter();
    SET(intenable, (GET(intenable) | (on & VP_LINES)) & ~(off & VP_LINES));
    vk_leave();
}

void vp_main(void)
{
    SET(intclear, ~0u);
    SET(ccompare0, GET(ccount) - 1);
    SET(intenable, 1u << TICK | 1u << SOFT | 1u << STILL | 1u << ASKED);
    begin();
}

/* ---- From CPU0 */

#define CORE1 0x600c0000        /* SYSTEM_CORE_1_CONTROL_0 */
#define CORE1_ADDRESS 0x600c0004
#define ASK 0x600c003c          /* SYSTEM_CPU_INTR_FROM_CPU_3 */
enum { STALL = 1, CLOCK = 2, RESET = 4 };

void vp_stop(void)
{
    REG(CORE1) = RESET | CLOCK;
    REG(CORE1) = RESET;
    REG(CORE1_ADDRESS) = 0;
    /* Its interrupts lead nowhere: 16 is an internal one. */
    for (uint32_t source = 0; source < 99; ++source)
        REG(ROUTE(source)) = 16;
    REG(ASK) = 0;
    REG(VP_STILL) = 0;
    vx_cpu1(false);
}

bool vp_ask(vp_shot_t *to)
{
    to->done = 0;
    vp_shot = to;
    __asm__ volatile ("memw");
    REG(ASK) = 1;
    for (uint32_t from = GET(ccount); !to->done;)
        if (GET(ccount) - from > 240000)        /* 1 ms at 240 MHz */
            return false;
    vx_cpu1(false);                             /* It halts in RAM. */
    return true;
}

void vp_start(void (*main)(void))
{
    vp_stop();
    memset(&vp_fault, 0, sizeof vp_fault);
    memset(handler, 0, sizeof handler);
    memset(vp_counts, 0, sizeof vp_counts);
    vp_unheard = 0;
    vp_under = NULL;
    begin = main;
    REG(ROUTE(ASKING)) = ASKED;
    REG(ROUTE(STILLING)) = STILL;
    vx_cpu1(true);
    /* Its two ways to the caches, for code and for constants. The system opens
     * only those of CPU0. */
    REG(0x600c4004) &= ~2u;                     /* EXTMEM_DCACHE_SHUT_CORE1_BUS */
    REG(0x600c4064) &= ~2u;                     /* EXTMEM_ICACHE_SHUT_CORE1_BUS */
    /* A stall that software asked for outlasts a reset. */
    REG(0x60008000) &= ~3u;
    REG(0x600080bc) &= ~(0x3fu << 20);
    REG(CORE1_ADDRESS) = (uint32_t)(uintptr_t)vp_entry;
    __asm__ volatile ("memw");
    REG(CORE1) = RESET | CLOCK;
    REG(CORE1) = CLOCK;
}
