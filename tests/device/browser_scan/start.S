/* The smallest start for QEMU's "sim" machine with the core of the S3: window handlers, a stack,
 * and the calls that reach files of the host. */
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
    .org vectors + 0x100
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
    .org vectors + 0x140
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
    .org vectors + 0x300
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
    movi a1, fault_stack
    movi a2, 0
    wsr.windowbase a2
    rsync
    movi a1, fault_stack
    movi a2, 1
    wsr.windowstart a2
    movi a2, 0x40020
    wsr.ps a2
    rsync
    movi a0, 0
    mov a3, a1
    addi a1, a1, -64
    addi a2, a1, -12
    s32i a3, a2, 0
    rsr.exccause a6
    rsr.epc1 a7
    rsr.excvaddr a8
    mov a12, a8
    mov a10, a6
    mov a11, a7
    call8 faulted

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
    movi a2, 255
    wsr.cpenable a2
    rsync
    movi a2, 0x600c0004
    movi a3, park
    s32i a3, a2, 0
    memw
    movi a0, 0
    movi a1, stack_top
    addi a1, a1, -64
    movi a2, bss_start
    movi a3, bss_end
    sub a3, a3, a2
    srli a3, a3, 2
    movi a4, 0
    loopnez a3, 1f
    s32i a4, a2, 0
    addi a2, a2, 4
1:  addi a3, a1, 64
    addi a2, a1, -12
    s32i a3, a2, 0
    call8 main
    mov a11, a10
    movi a10, 1
    call8 simcall

/* simcall(number, a, b, c) */
    .global simcall
    .align 4
simcall:
    entry a1, 32
    simcall
    retw

/* The second core asks for an address and would share the emulated time. */
    .align 4
park:
    waiti 15
    j park
