/* Vectors and the task switch of CPU1 (port_s3.h).
 *
 * Every switch is an interrupt of level 1, also one that a task asks for
 * (vk_port_pend raises the software interrupt). So there is one way in and
 * one way out, and a task is always kept whole. */
#include "port_s3.h"

    .section .vendor_vectors,"ax"
    .align 1024
    .global vp_vectors
    .type vp_vectors, @function /* all of this section, for ramcheck.py */
vp_vectors:
    .org 0x000                  /* WindowOverflow4 */
    s32e a0, a5, -16
    s32e a1, a5, -12
    s32e a2, a5, -8
    s32e a3, a5, -4
    rfwo
    .org 0x040
underflow4:
    l32e a0, a5, -16
    l32e a1, a5, -12
    l32e a2, a5, -8
    l32e a3, a5, -4
    rfwu
    .org 0x080                  /* WindowOverflow8 */
    s32e a0, a9, -16
    l32e a0, a1, -12
    s32e a1, a9, -12
    s32e a2, a9, -8
    s32e a3, a9, -4
    s32e a4, a0, -32
    s32e a5, a0, -28
    s32e a6, a0, -24
    s32e a7, a0, -20
    rfwo
    .org 0x0c0
underflow8:
    l32e a0, a9, -16
    l32e a1, a9, -12
    l32e a2, a9, -8
    l32e a7, a1, -12
    l32e a3, a9, -4
    l32e a4, a7, -32
    l32e a5, a7, -28
    l32e a6, a7, -24
    l32e a7, a7, -20
    rfwu
    .org 0x100                  /* WindowOverflow12 */
    s32e a0, a13, -16
    l32e a0, a1, -12
    s32e a1, a13, -12
    s32e a2, a13, -8
    s32e a3, a13, -4
    s32e a4, a0, -48
    s32e a5, a0, -44
    s32e a6, a0, -40
    s32e a7, a0, -36
    s32e a8, a0, -32
    s32e a9, a0, -28
    s32e a10, a0, -24
    s32e a11, a0, -20
    rfwo
    .org 0x140
underflow12:
    l32e a0, a13, -16
    l32e a1, a13, -12
    l32e a2, a13, -8
    l32e a11, a1, -12
    l32e a3, a13, -4
    l32e a4, a11, -48
    l32e a5, a11, -44
    l32e a6, a11, -40
    l32e a7, a11, -36
    l32e a8, a11, -32
    l32e a9, a11, -28
    l32e a10, a11, -24
    l32e a11, a11, -20
    rfwu
    .org 0x180                  /* Levels 2 to 4 are never enabled. */
    movi a0, VP_LEVEL
    j broken
    .org 0x1c0
    movi a0, VP_LEVEL
    j broken
    .org 0x200
    movi a0, VP_LEVEL
    j broken
    .org 0x240                  /* Level 5: CPU0 asks (vp_ask). */
    wsr.excsave5 a0
    j shoot
    .org 0x280                  /* BREAK, and no debugger. */
    movi a0, VP_BREAK
    j broken
    .org 0x2c0                  /* NMI, never routed here. */
    movi a0, VP_LEVEL
    j broken
    .org 0x300                  /* Kernel: a fault before the first task. */
    movi a0, VP_KERNEL
    j broken
    .org 0x340                  /* User */
    wsr.excsave1 a0
    rsr.exccause a0
    beqi a0, 4, 1f
    beqi a0, 5, 2f
    movi a0, VP_EXCEPTION
    j broken
1:  j interrupt
2:  j alloca
    .org 0x3c0
    movi a0, VP_DOUBLE
    j broken
    .org 0x400

/* MOVSP moves the save area of the caller's registers, so it wants them in
 * registers first. Go back to the caller's window, tell PS where we came
 * from, and let the underflow handler for the caller's kind of call load
 * them. It then runs MOVSP again. */
    .align 4
alloca:
    rsr.windowbase a0
    rotw -1                     /* a0 is a4 now, a0 to a3 are free */
    rsr.ps a2
    extui a3, a2, 8, 4
    xor a3, a3, a4
    rsr.excsave1 a4
    slli a3, a3, 8
    xor a2, a2, a3
    wsr.ps a2
    rsync
    bbci a4, 31, 1f
    rotw -1
    bbci a8, 30, 2f
    rotw -1
    j underflow12
1:  j underflow4
2:  j underflow8

/* Nothing here returns. */
    .align 4
    .literal_position
broken:
    wsr.excsave2 a0
    movi a0, vp_fault
    s32i a1, a0, 16
    rsr.epc1 a1
    s32i a1, a0, 4
    rsr.exccause a1
    s32i a1, a0, 8
    rsr.excvaddr a1
    s32i a1, a0, 12
    rsr.depc a1
    s32i a1, a0, 20
    rsr.epc6 a1
    s32i a1, a0, 24
    memw
    rsr.excsave2 a1
    s32i a1, a0, 0
    memw
    .global vp_halt
vp_halt:
    waiti 15
    j vp_halt

/* All 64 registers from the running window on, and where it was. */
    .macro shot                 /* sixteen, with a0 in EXCSAVE5 */
    rsr.excsave4 a0
    .irp n, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    s32i a\n, a0, 4 * \n
    .endr
    rsr.excsave5 a1
    s32i a1, a0, 0
    addi a1, a0, 64
    wsr.excsave4 a1
    rotw 4
    wsr.excsave5 a0
    .endm
    .align 4
    .literal_position
shoot:
    movi a0, vp_shot
    l32i a0, a0, 0
    wsr.excsave4 a0
    shot
    shot
    shot
    shot
    rsr.excsave4 a0             /* The same window again. */
    rsr.windowbase a1
    s32i a1, a0, VP_SHOT_BASE
    rsr.windowstart a1
    s32i a1, a0, VP_SHOT_START
    rsr.epc5 a1
    s32i a1, a0, VP_SHOT_PC
    rsr.eps5 a1
    s32i a1, a0, VP_SHOT_PS
    rsr.epc1 a1
    s32i a1, a0, VP_SHOT_EPC1
    movi a1, 1
    memw
    s32i a1, a0, VP_SHOT_DONE
    memw
    j vp_halt

/* From the vector with a0 in EXCSAVE1. */
    .align 4
    .literal_position
interrupt:
    addi a0, a1, -(VP_FRAME + 16)
    s32i a1, a0, VP_A(1)
    s32i a2, a0, VP_A(2)
    s32i a3, a0, VP_A(3)
    s32i a4, a0, VP_A(4)
    s32i a5, a0, VP_A(5)
    s32i a6, a0, VP_A(6)
    s32i a7, a0, VP_A(7)
    s32i a8, a0, VP_A(8)
    s32i a9, a0, VP_A(9)
    s32i a10, a0, VP_A(10)
    s32i a11, a0, VP_A(11)
    s32i a12, a0, VP_A(12)
    s32i a13, a0, VP_A(13)
    s32i a14, a0, VP_A(14)
    s32i a15, a0, VP_A(15)
    rsr.excsave1 a2
    s32i a2, a0, VP_A(0)
    rsr.ps a2
    s32i a2, a0, VP_PS
    rsr.epc1 a2
    s32i a2, a0, VP_PC
    rsr.sar a2
    s32i a2, a0, VP_SAR
    rsr.lbeg a2
    s32i a2, a0, VP_LBEG
    rsr.lend a2
    s32i a2, a0, VP_LEND
    rsr.lcount a2
    s32i a2, a0, VP_LCOUNT
    movi a2, 0
    wsr.lcount a2               /* The handler may run past the same LEND. */
    rsr.scompare1 a2
    s32i a2, a0, VP_SCOMPARE1
    rsr.br a2
    s32i a2, a0, VP_BR
    rur.fcr a2
    s32i a2, a0, VP_FCR
    rur.fsr a2
    s32i a2, a0, VP_FSR
    ssi f0, a0, VP_F(0)
    ssi f1, a0, VP_F(1)
    ssi f2, a0, VP_F(2)
    ssi f3, a0, VP_F(3)
    ssi f4, a0, VP_F(4)
    ssi f5, a0, VP_F(5)
    ssi f6, a0, VP_F(6)
    ssi f7, a0, VP_F(7)
    ssi f8, a0, VP_F(8)
    ssi f9, a0, VP_F(9)
    ssi f10, a0, VP_F(10)
    ssi f11, a0, VP_F(11)
    ssi f12, a0, VP_F(12)
    ssi f13, a0, VP_F(13)
    ssi f14, a0, VP_F(14)
    ssi f15, a0, VP_F(15)
    movi a2, 0x40023            /* WOE, UM, level 3 */
    wsr.ps a2
    rsync
    /* Every older frame goes to its stack while a1 is still the pointer that
     * leads there. Touching the last register of the next three quads makes
     * the window handlers do it, five times around all sixteen. */
    and a12, a12, a12
    rotw 3
    and a12, a12, a12
    rotw 3
    and a12, a12, a12
    rotw 3
    and a12, a12, a12
    rotw 3
    and a12, a12, a12
    rotw 4
    mov a2, a0
    movi a1, vp_isr_top - 64    /* vp_entry has left a caller for it there. */
    mov a10, a2
    movi a8, vp_dispatch
    callx8 a8
    mov a1, a10

/* a1 is the frame of the task that goes on. No other window is in use. */
restore:
    l32i a2, a1, VP_PS
    wsr.ps a2                   /* EXCM: nothing comes in between any more. */
    rsync
    l32i a2, a1, VP_PC
    wsr.epc1 a2
    l32i a2, a1, VP_SAR
    wsr.sar a2
    l32i a2, a1, VP_LBEG
    wsr.lbeg a2
    l32i a2, a1, VP_LEND
    wsr.lend a2
    l32i a2, a1, VP_LCOUNT
    wsr.lcount a2
    l32i a2, a1, VP_SCOMPARE1
    wsr.scompare1 a2
    l32i a2, a1, VP_BR
    wsr.br a2
    l32i a2, a1, VP_FCR
    wur.fcr a2
    l32i a2, a1, VP_FSR
    wur.fsr a2
    isync
    lsi f0, a1, VP_F(0)
    lsi f1, a1, VP_F(1)
    lsi f2, a1, VP_F(2)
    lsi f3, a1, VP_F(3)
    lsi f4, a1, VP_F(4)
    lsi f5, a1, VP_F(5)
    lsi f6, a1, VP_F(6)
    lsi f7, a1, VP_F(7)
    lsi f8, a1, VP_F(8)
    lsi f9, a1, VP_F(9)
    lsi f10, a1, VP_F(10)
    lsi f11, a1, VP_F(11)
    lsi f12, a1, VP_F(12)
    lsi f13, a1, VP_F(13)
    lsi f14, a1, VP_F(14)
    lsi f15, a1, VP_F(15)
    l32i a15, a1, VP_A(15)
    l32i a14, a1, VP_A(14)
    l32i a13, a1, VP_A(13)
    l32i a12, a1, VP_A(12)
    l32i a11, a1, VP_A(11)
    l32i a10, a1, VP_A(10)
    l32i a9, a1, VP_A(9)
    l32i a8, a1, VP_A(8)
    l32i a7, a1, VP_A(7)
    l32i a6, a1, VP_A(6)
    l32i a5, a1, VP_A(5)
    l32i a4, a1, VP_A(4)
    l32i a3, a1, VP_A(3)
    l32i a2, a1, VP_A(2)
    l32i a0, a1, VP_A(0)
    l32i a1, a1, VP_A(1)
    rfe

/* void vk_port_begin(void *sp): forget who called, and go on with that task. */
    .align 4
    .global vk_port_begin
    .type vk_port_begin, @function
vk_port_begin:
    entry a1, 32
    rsil a3, 3
    rsr.windowbase a4
    movi a5, 1
    ssl a4
    sll a5, a5
    wsr.windowstart a5
    rsync
    mov a1, a2
    j restore
    .size vk_port_begin, .-vk_port_begin

/* Where the ROM of CPU1 calls. Its stack is not ours. */
    .align 4
    .literal_position
    .global vp_entry
    .type vp_entry, @function
vp_entry:
    entry a1, 32
    rsil a2, 3
    rsr.windowbase a4
    movi a5, 1
    ssl a4
    sll a5, a5
    wsr.windowstart a5
    rsync
    movi a2, vp_vectors
    wsr.vecbase a2
    movi a2, 0
    wsr.intenable a2
    movi a2, 1                  /* The FPU, and nothing of the vector unit. */
    wsr.cpenable a2
    rsync
    movi a0, 0
    movi a3, vp_isr_top
    addi a1, a3, -64
    addi a4, a1, -12
    s32i a3, a4, 0
    movi a8, vp_main
    callx8 a8
    j vp_halt
    .size vp_entry, .-vp_entry
    .size vp_vectors, .-vp_vectors

    .section .bss.vp_isr_stack,"aw",@nobits
    .align 16
    .global vp_isr_stack
vp_isr_stack:
    .space VP_ISR_STACK
    .global vp_isr_top
vp_isr_top:
