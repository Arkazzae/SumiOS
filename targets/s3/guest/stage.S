    .section .text.stage,"ax"
    .align 4
    .global _stage
_stage:
    j .Lbegin
    .literal_position
    .align 4
.Lbegin:
    rsil a2, 5
    /* Nobody to return to: one live register window (boot/loader/start.S). */
    movi a2, 0
    wsr.windowbase a2
    rsync
    movi a2, 1
    wsr.windowstart a2
    rsync
    movi a0, 0
    movi a3, stack_top
    addi a1, a3, -64
    addi a2, a1, -12
    s32i a3, a2, 0
    memw
    call8 stage
    /* An application is called as a function, with interrupts allowed and
     * none enabled, as ESP-IDF's second stage does. */
    movi a2, 0
    wsr.intenable a2
    movi a2, 0x40020 /* PS: windows and user mode. */
    wsr.ps a2
    rsync
    isync
    mov a8, a10
    callx8 a8
.Lstop:
    j .Lstop
