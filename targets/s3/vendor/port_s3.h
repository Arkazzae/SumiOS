/* CPU1 for the kernel of the closed radio driver. The rest of the system runs
 * on CPU0 and shares only memory with it.
 *
 * On CPU1 every interrupt has level 1 and none is taken inside another. A
 * critical section is a mask on this one CPU. Its vectors, its handler and
 * its stacks are apart from those of CPU0, so a fault here stops CPU1 alone:
 * vp_fault says where, and vp_stop() puts the CPU back into its reset. */
#pragma once

/* A frame below the interrupted stack pointer, in words. The 16 bytes above
 * it hold registers of the caller's caller and stay as they are. */
#define VP_A(n) (4 * (n))
#define VP_PS 64
#define VP_PC 68
#define VP_SAR 72
#define VP_LBEG 76
#define VP_LEND 80
#define VP_LCOUNT 84
#define VP_SCOMPARE1 88
#define VP_BR 92
#define VP_FCR 96
#define VP_FSR 100
#define VP_F(n) (104 + 4 * (n))
#define VP_FRAME 176            /* 168 used, a multiple of 16 */
#define VP_ISR_STACK 2560       /* bytes for every interrupt handler */

/* vp_shot_t behind its registers. */
#define VP_SHOT_BASE 0
#define VP_SHOT_START 4
#define VP_SHOT_PC 8
#define VP_SHOT_PS 12
#define VP_SHOT_EPC1 16
#define VP_SHOT_DONE 20

/* What stopped CPU1. */
#define VP_EXCEPTION 1
#define VP_KERNEL 2             /* before the first task */
#define VP_DOUBLE 3
#define VP_BREAK 4
#define VP_LEVEL 5              /* an interrupt that is never enabled */
#define VP_STACK 6              /* a task left its stack */
#define VP_DEAF 7               /* it did not stand still for the flash (across.h) */
#define VP_TAKEN 8              /* it never ran: a large app's pictures have CPU1 (../core1.h) */

#ifndef __ASSEMBLER__
#include <stdbool.h>
#include <stdint.h>

/* The interrupts of CPU1 that a peripheral can have: level 1, and as long as
 * the source asks. Of these the port keeps 18 for itself (across.h). */
#define VP_LINES 0x0002333fu
#define VP_STILL 0x600c0034u    /* SYSTEM_CPU_INTR_FROM_CPU_1: CPU0 asks for it here */

typedef struct {
    volatile uint32_t kind;     /* 0 while all is well */
    uint32_t pc, cause, address, sp;
    uint32_t double_pc, break_pc;
    const char *task;
} vp_fault_t;
extern vp_fault_t vp_fault;

/* The register file from the running window on, and where CPU1 was. */
typedef struct {
    uint32_t a[64], base, start, pc, ps, epc1;
    volatile uint32_t done;
} vp_shot_t;

/* From CPU0. main() starts the kernel's tasks and ends in vk_run(). While the
 * other user of CPU1 has it, vp_fault says VP_TAKEN and nothing runs. */
void vp_start(void (*main)(void));
void vp_stop(void);
/* Stops CPU1 where it is, also behind its mask, and gets its registers. False
 * if it does not answer: a fault has stopped it already, or it waits for a bus
 * that does not. Only vp_stop() may follow. */
bool vp_ask(vp_shot_t *to);

extern uint32_t vp_unheard;     /* interrupts that came without a handler */
/* How often each interrupt of CPU1 was served: 6 is the kernel's clock, 7 its
 * switch, 18 that CPU0 changes the flash. And the frame of the task under the
 * one that is served now. */
extern uint32_t vp_counts[19];
extern const uint32_t *vp_under;
#endif
