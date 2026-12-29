/* Copy the stage to where no image has a segment and go there. The system's
 * stack may lie under it, so nothing here touches a stack or comes back. */
    .section .rodata.guest_stage,"a"
    .align 4
stage_begin:
    .incbin "guest_stage.raw"
    .align 4
stage_end:

    .section .text.guest_jump,"ax"
    .literal_position
    .align 4
    .global guest_jump
    .type guest_jump, @function
guest_jump:
    entry a1, 32
    movi a2, stage_begin
    movi a3, stage_end
    movi a4, 0x3fce0000
    movi a5, 0x403d0000
    mov a7, a5
    /* By both buses. In the chip they lead to the same memory. In the
     * emulator they do not. */
.Lcopy:
    l32i a6, a2, 0
    s32i a6, a4, 0
    s32i a6, a5, 0
    addi a2, a2, 4
    addi a4, a4, 4
    addi a5, a5, 4
    bltu a2, a3, .Lcopy
    memw
    isync
    jx a7
    .size guest_jump, . - guest_jump
