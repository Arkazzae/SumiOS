/* CPU0 idle, and with S3_GUARD the vectors of the running system.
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
    rsr.vecbase a3
    rsr.intenable a4
    movi a5, idle_vectors
    movi a6, 1
    slli a6, a6, 15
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
    /* Only this frame is live, on the whole stack from the top. Whatever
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
