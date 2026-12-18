    .section .text.boot,"ax"
    .align 4
    .global _start
_start:
    rsr.ccount a10
    rsil a2, 5
    movi a1, stack_top
    movi a2, bss_start
    movi a3, bss_end
    movi a4, 0
.Lzero:
    s32i a4, a2, 0
    addi a2, a2, 4
    bltu a2, a3, .Lzero
    call8 probe
.Lidle:
    j .Lidle
