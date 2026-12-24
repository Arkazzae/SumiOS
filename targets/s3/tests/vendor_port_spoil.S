/* Leaves nothing in the registers that a switch has to keep, through all of
 * the register file. */
    .macro spoil next
    entry a1, 32
    movi a2, 0x5a5a5a5a
    mov a3, a2
    mov a4, a2
    mov a5, a2
    mov a6, a2
    mov a7, a2
    call8 \next
    retw
    .endm
    .text
    .literal_position
    .align 4
s7: entry a1, 32
    movi a2, 17
    wsr.sar a2
    movi a2, 0xffff
    wsr.br a2
    wsr.scompare1 a2
    movi a2, 3
    wur.fcr a2
    movi a2, 0x80
    wur.fsr a2
    movi a2, 0x7fc00000
    wfr f0, a2
    wfr f1, a2
    wfr f2, a2
    wfr f3, a2
    wfr f4, a2
    wfr f5, a2
    wfr f6, a2
    wfr f7, a2
    wfr f8, a2
    wfr f9, a2
    wfr f10, a2
    wfr f11, a2
    wfr f12, a2
    wfr f13, a2
    wfr f14, a2
    wfr f15, a2
    movi a2, 3
    loop a2, 1f
    nop
1:  retw
    .align 4
s6: spoil s7
    .align 4
s5: spoil s6
    .align 4
s4: spoil s5
    .align 4
s3: spoil s4
    .align 4
s2: spoil s3
    .align 4
s1: spoil s2
    .align 4
    .global vendor_spoil
vendor_spoil: spoil s1

/* void vendor_keep(uint32_t out[56]): fill everything that a switch keeps,
 * let interrupts come, then write it all down. */
    .align 4
    .global vendor_keep
vendor_keep:
    entry a1, 96
    s32i a0, a1, 0
    s32i a2, a1, 4
    movi a3, 0x11
    wsr.sar a3
    movi a3, 0xa5c3
    wsr.br a3
    movi a3, 0x1234567
    wsr.scompare1 a3
    movi a3, 2
    wur.fcr a3
    movi a3, 0x280
    wur.fsr a3
    movi a3, 0x3f800000
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    addi a3, a3, 1
    wfr f\n, a3
    .endr
    movi a0, 0x100
    .irp n, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    addi a\n, a0, \n
    .endr
    movi a2, 9
    loop a2, 1f
    addi a2, a2, 1
    addi a0, a0, 1
1:  s32i a3, a1, 8
    l32i a3, a1, 4
    s32i a0, a3, 0
    s32i a2, a3, 8
    l32i a2, a1, 8
    s32i a2, a3, 12
    .irp n, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    s32i a\n, a3, 4 * \n
    .endr
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    ssi f\n, a3, 64 + 4 * \n
    .endr
    rsr.sar a2
    s32i a2, a3, 128
    rsr.br a2
    s32i a2, a3, 132
    rsr.scompare1 a2
    s32i a2, a3, 136
    rur.fcr a2
    s32i a2, a3, 140
    rur.fsr a2
    s32i a2, a3, 144
    rsr.lcount a2
    s32i a2, a3, 148
    l32i a0, a1, 0
    retw

/* The body a2 times by the loop registers, or with 0 once without them.
 * Returns how often it ran. */
    .global vendor_loop
    .align 4
vendor_loop:
    entry a1, 32
    movi a3, 0
    beqz a2, 1f
    loop a2, 2f
1:  addi a3, a3, 1
    nop
2:  mov a2, a3
    retw

/* vendor_grows by the other two calls, with something in every register that
 * it has to leave alone. */
    .global vendor_grows4
    .align 4
vendor_grows4:
    entry a1, 32
    movi a3, 0x1357
    mov a6, a2
    call4 vendor_grows
    add a2, a6, a3
    addi a2, a2, -0x57
    retw
    .global vendor_grows12
    .align 4
vendor_grows12:
    entry a1, 48
    .irp n, 3, 4, 5, 6, 7, 8, 9, 10, 11
    movi a\n, 0x100 << (\n - 3)
    .endr
    mov a14, a2
    call12 vendor_grows
    mov a2, a14
    .irp n, 3, 4, 5, 6, 7, 8, 9, 10, 11
    add a2, a2, a\n
    .endr
    retw
