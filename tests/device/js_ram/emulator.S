/* The least that QEMU's esp32s3 machine needs to run a program from its RAM: window handlers, a
 * stack, and calls to the host for what the program prints. Not for the chip. */
    .section .vectors,"ax"
    .global vectors
    .align 1024
vectors:
    .org vectors + 0x00
    s32e a0, a5, -16
    s32e a1, a5, -12
    s32e a2, a5, -8
    s32e a3, a5, -4
    rfwo
    .org vectors + 0x40
    l32e a0, a5, -16
    l32e a1, a5, -12
    l32e a2, a5, -8
    l32e a3, a5, -4
    rfwu
    .org vectors + 0x80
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
    .org vectors + 0xc0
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
    .org vectors + 0x300            /* Any fault: leave with 99. */
    j fault
    .org vectors + 0x340
    j fault
    .org vectors + 0x3c0
    j fault
    .org vectors + 0x400

    .text
    .align 4
    .literal_position
fault:
    movi a2, 1
    movi a3, 99
    simcall
    j fault

    .global _start
    .align 4
_start:
    movi a2, vectors
    wsr.vecbase a2
    movi a2, 0
    wsr.windowbase a2
    rsync
    movi a2, 1
    wsr.windowstart a2
    movi a2, 0x40020
    wsr.ps a2
    movi a2, 9                      /* The FPU and the vector unit. */
    wsr.cpenable a2
    rsync
    /* The second core asks here where to start. Without an answer it would run on and take half of
     * the emulated time. */
    movi a2, 0x600c0004
    movi a3, park
    s32i a3, a2, 0
    memw
    movi a0, 0
    movi a1, stack_top
    addi a3, a1, 0
    addi a1, a1, -64
    addi a2, a1, -12
    s32i a3, a2, 0
    movi a2, bss_start
    movi a3, bss_end
    sub a3, a3, a2
    srli a3, a3, 2
    movi a4, 0
    loopnez a3, .Lzeroed
    s32i a4, a2, 0
    addi a2, a2, 4
.Lzeroed:
    call8 measure_parser
    movi a2, 1
    movi a3, 0
    simcall

/* host_call(number, a, b, c) */
    .global host_call
    .align 4
host_call:
    entry a1, 32
    simcall
    retw

    .align 4
park:
    waiti 15
    j park
