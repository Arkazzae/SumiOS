/* CPU0 idle only. Enter and leave at interrupt level 5. Switch VECBASE
 * after entry and restore it before retw, so register windows always
 * spill/fill through the ROM. No calls, loads or stores in between.
 * CCOMPARE1 is CPU interrupt 15 (level 3). Only it can wake WAITI here. */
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
idle_vectors:
    /* Keep unexpected exceptions in this tiny critical section local. */
    .rept 7
    1: j 1b
    .align 64
    .endr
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
    .rept 8
    .align 64
    1: j 1b
    .endr
