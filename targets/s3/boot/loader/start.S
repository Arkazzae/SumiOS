    .section .text.boot,"ax"
    .align 4
    .global _start
_start:
    rsil a2, 5
    /* No return to the ROM caller. Begin with one live register window. */
    movi a2, 0
    wsr.windowbase a2
    rsync
    movi a2, 1
    wsr.windowstart a2
    rsync
    /* A window overflow spills via the previous frame pointer at SP - 12. */
    movi a0, 0
    movi a3, stack_top
    addi a1, a3, -64
    addi a2, a1, -12
    s32i a3, a2, 0
    memw
    call8 boot
    beqz a10, .Lstop
    memw
    isync
    jx a10
.Lstop:
    j .Lstop
