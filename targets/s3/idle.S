#include "core1.h"
#ifdef S3_BLE
#include "ble/interrupt.h"
#endif
/* CPU0 idle, and with S3_GUARD the vectors of the running system. CPU1 has both
 * while it sends pictures (send.c).
 * Enter and leave s3_idle_until at interrupt level 5. Switch VECBASE after
 * entry and restore it before retw, so register windows always spill and
 * fill through the ROM's code or the same code below. No calls, loads or
 * stores in between. CCOMPARE1 is CPU interrupt 15 (level 3). Only it can
 * wake WAITI here. */
    .section .text.s3_idle,"ax"
    .align 4
    .global s3_idle_until
    .type s3_idle_until, @function
s3_idle_until:
    entry a1, 32
#ifdef S3_BLE
    /* The caller is at level 2 while Bluetooth is on, else at 5. The timer
     * must not be taken before waiti. */
    rsil a8, 5
#endif
    rsr.vecbase a3
    rsr.intenable a4
    movi a5, idle_vectors
    movi a6, 1
    slli a6, a6, 15
#ifdef S3_BLE
    or a6, a6, a4               /* Bluetooth wakes too: a2 stays 0. */
#endif
    wsr.ccompare1 a2
    rsync
    /* Recheck the deadline after arming. Never sleep through a wrap
     * when the tick has already arrived. Intervals are below 2^31. */
    rsr.ccount a7
    sub a7, a2, a7
    movi a2, 0
    blti a7, 1, .Llate
    wsr.vecbase a5
    wsr.intenable a6
    rsync
    waiti 2
    rsil a7, 5
    wsr.intenable a4
    wsr.vecbase a3
    rsync
.Llate:
#ifdef S3_BLE
    wsr.ps a8
    rsync
#endif
    retw
    .size s3_idle_until, .-s3_idle_until

    .section .idle_vectors,"ax"
    .align 1024
    .global idle_vectors
idle_vectors:
#ifdef S3_GUARD
    /* The system's vectors for good (guard.c), not only while idle. The
     * windows as in the ROM, faults and the watchdog's NMI to s3_fault. */
    .org 0x000                  /* WindowOverflow4 */
    s32e a0, a5, -16
    s32e a1, a5, -12
    s32e a2, a5, -8
    s32e a3, a5, -4
    rfwo
    .org 0x040                  /* WindowUnderflow4 */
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
    .org 0x0c0                  /* WindowUnderflow8 */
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
    .org 0x140                  /* WindowUnderflow12 */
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
    .org 0x180                  /* Level 2 is never enabled. */
1:  j 1b
#else
    /* Keep unexpected exceptions in this tiny critical section local. */
    .rept 7
    1: j 1b
    .align 64
    .endr
#endif
    .org 0x1c0
#ifdef S3_BLE
    /* Bluetooth's line is enabled: any instruction may be interrupted. */
    wsr.excsave3 a0
    rsr.intenable a0
    bbci a0, S3_BLE_LINE, 1f
    j ble_interrupt
1:  rsr.excsave3 a0
#endif
    /* The only interrupted instruction is waiti. a2 is its result,
     * a7 is scratch. Clear the pending match before returning. */
    movi a7, 0
    wsr.intenable a7
    rsr.ccount a7
    wsr.ccompare1 a7
    movi a2, 1
    rsync
    rfi 3
#ifdef S3_GUARD
    /* Nothing below returns, so any register but a0, the way back of the
     * code that was stopped, is free. s3_fault takes kind, address, way
     * back, cause and data address in a10 to a14. The numbers of the
     * kinds are those of crash.h. */
    .org 0x200                  /* Levels 4 and 5 are never enabled. */
1:  j 1b
    .org 0x240
1:  j 1b
    .org 0x280                  /* Debug: BREAK, and no debugger. */
    movi a10, 4
    rsr.epc6 a11
    mov a12, a0
    rsr.debugcause a13
    movi a14, 0
    j fault
    .org 0x2c0                  /* NMI: the watchdog's first stage. */
    movi a10, 1
    rsr.epc7 a11
    mov a12, a0
    movi a13, 0
    movi a14, 0
    j fault
    .org 0x300                  /* Kernel. */
    wsr.excsave1 a0
    j 1f
    .org 0x340                  /* User. */
    wsr.excsave1 a0
    rsr.exccause a0
    bnei a0, 5, 1f
    /* MOVSP with the caller's frame in registers. The ROM's vector knows
     * how; a0 is already where its first instruction would put it. */
    movi a0, 1
    slli a0, a0, 30
    addmi a0, a0, 0x300
    addi a0, a0, 0x43
    jx a0
1:  movi a10, 2
    rsr.epc1 a11
    rsr.excsave1 a12
    rsr.exccause a13
    rsr.excvaddr a14
    j fault
    .org 0x3c0                  /* Double. */
    movi a10, 3
    rsr.depc a11
    mov a12, a0
    rsr.exccause a13
    rsr.excvaddr a14
    j fault
    .org 0x400

    .section .text.s3_fault_entry,"ax"
    .align 4
    .type fault, @function
fault:
    /* CPU1 leaves a note and stops. CPU0 finds it and goes on without. */
    rsr.prid a2                 /* 0xcdcd or 0xabab */
    bbci a2, 13, 1f
    movi a2, ram_core1
    s32i a11, a2, S3_CORE1_FAULT + 4
    s32i a12, a2, S3_CORE1_FAULT + 8
    s32i a13, a2, S3_CORE1_FAULT + 12
    s32i a14, a2, S3_CORE1_FAULT + 16
    memw
    s32i a10, a2, S3_CORE1_FAULT
    memw
2:  waiti 15
    j 2b
1:  /* Only this frame is live, on the whole stack from the top. Whatever
     * was there is lost, and may have been the reason. */
    movi a2, 0
    wsr.lcount a2
    rsr.windowbase a2
    movi a3, 1
    ssl a2
    sll a3, a3
    wsr.windowstart a3
    rsync
    movi a0, 0
    movi a3, stack_top
    addi a1, a3, -64
    addi a2, a1, -12
    s32i a3, a2, 0
    movi a2, 0x40027            /* WOE, UM, level 7 */
    wsr.ps a2
    rsync
    movi a8, s3_fault
    callx8 a8
    .size fault, .-fault
#else
    .rept 8
    .align 64
    1: j 1b
    .endr
#endif

#ifdef S3_BLE
/* The Bluetooth interrupt, from the level 3 vector with a0 in EXCSAVE3. Its
 * handler is C code in flash, so every register of the code that was
 * interrupted is kept at the start of Bluetooth's memory, and the handler gets a stack of its own. The
 * stack it was interrupted on may be a fiber's with no room.
 *
 * It runs only at levels below 3, so never inside a window handler or while
 * the caches are off (flash.c), and never inside itself. It does not keep the
 * registers of the FPU and of the vector unit: ramcheck.py makes sure that
 * the handler has no such instruction. */
    .section .text.s3_idle,"ax"  /* Resident, as the wait itself. */
    .align 4
    .literal_position
    .type ble_interrupt, @function
ble_interrupt:
    movi a0, ram_ble            /* s3_ble_kept_t, ble/interrupt.h */
    s32i a1, a0, 4
    s32i a2, a0, 8
    s32i a3, a0, 12
    s32i a4, a0, 16
    s32i a5, a0, 20
    s32i a6, a0, 24
    s32i a7, a0, 28
    s32i a8, a0, 32
    s32i a9, a0, 36
    s32i a10, a0, 40
    s32i a11, a0, 44
    s32i a12, a0, 48
    s32i a13, a0, 52
    s32i a14, a0, 56
    s32i a15, a0, 60
    rsr.excsave3 a2
    s32i a2, a0, 0
    rsr.sar a2
    s32i a2, a0, 64
    rsr.lbeg a2
    s32i a2, a0, 68
    rsr.lend a2
    s32i a2, a0, 72
    rsr.lcount a2
    s32i a2, a0, 76
    movi a2, 0
    wsr.lcount a2               /* The handler may run into the same LEND. */
    movi a2, 0x40023            /* WOE, UM, level 3 */
    wsr.ps a2
    rsync
    /* Every older frame goes to its stack, while a1 is still the one that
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
    l32i a1, a0, 80             /* the handler's stack */
    movi a8, s3_ble_interrupt
    callx8 a8
    /* The timer of s3_idle_until may be due as well. It is enabled only
     * there. Do for it what the vector does. */
    rsr.intenable a2
    rsr.interrupt a3
    and a3, a2, a3
    bbci a3, 15, 1f
    movi a3, 1
    s32i a3, a0, 8
    slli a3, a3, 15
    xor a2, a2, a3
    wsr.intenable a2
    rsr.ccount a3
    wsr.ccompare1 a3
1:  l32i a2, a0, 64
    wsr.sar a2
    l32i a2, a0, 68
    wsr.lbeg a2
    l32i a2, a0, 72
    wsr.lend a2
    l32i a2, a0, 76
    wsr.lcount a2
    isync
    l32i a15, a0, 60
    l32i a14, a0, 56
    l32i a13, a0, 52
    l32i a12, a0, 48
    l32i a11, a0, 44
    l32i a10, a0, 40
    l32i a9, a0, 36
    l32i a8, a0, 32
    l32i a7, a0, 28
    l32i a6, a0, 24
    l32i a5, a0, 20
    l32i a4, a0, 16
    l32i a3, a0, 12
    l32i a2, a0, 8
    l32i a1, a0, 4
    l32i a0, a0, 0
    rfi 3
    .size ble_interrupt, .-ble_interrupt
#endif
