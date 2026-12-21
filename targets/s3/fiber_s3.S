/* Fiber switch for the windowed ABI. The native runtime keeps PS.INTLEVEL
 * at 5 outside idle.S, so no interrupt can run on a half-switched stack.
 * Window overflow and underflow go through the ROM's vectors.
 *
 * The ESP32-S3 has 64 address registers, 16 quads. s3_fiber_swap's frame
 * starts at quad 0 and owns quads 0 to 3. Every older live frame starts
 * at one of quads 4 to 15. Each spill helper is entered with call12, so
 * they start at quads 3, 6, 9 and 12, and each one writes a4, a8 and a12.
 * Those writes cover quads 4 to 15. Every write to a quad that belongs
 * to a live frame raises a window overflow, which stores the oldest live
 * frame to its stack, until no older frame is left in a register.
 *
 * After the helpers return, only the swap frame is live. Its a0 and a1
 * are all that a resume needs. The next retw finds the caller's quad
 * empty and takes an underflow, which loads the caller from the stack
 * that a1 now points to. */

    .section .text.s3_fiber_swap,"ax"
    .align 4
    .global s3_fiber_swap
    .global s3_fiber_leave
    .type s3_fiber_swap, @function
    .type s3_fiber_leave, @function
/* void s3_fiber_swap(context *save, context *load) */
s3_fiber_leave:
s3_fiber_swap:
    entry a1, 48
    call12 s3_fiber_spill1
    s32i a0, a2, 0
    s32i a1, a2, 4
    l32i a0, a3, 0
    l32i a1, a3, 4
    retw
    .size s3_fiber_swap, .-s3_fiber_swap
    .size s3_fiber_leave, .-s3_fiber_leave

    .align 4
    .type s3_fiber_spill1, @function
s3_fiber_spill1:
    entry a1, 48
    movi a4, 0
    movi a8, 0
    call12 s3_fiber_spill2
    retw
    .size s3_fiber_spill1, .-s3_fiber_spill1

    .align 4
    .type s3_fiber_spill2, @function
s3_fiber_spill2:
    entry a1, 48
    movi a4, 0
    movi a8, 0
    call12 s3_fiber_spill3
    retw
    .size s3_fiber_spill2, .-s3_fiber_spill2

    .align 4
    .type s3_fiber_spill3, @function
s3_fiber_spill3:
    entry a1, 48
    movi a4, 0
    movi a8, 0
    call12 s3_fiber_spill4
    retw
    .size s3_fiber_spill3, .-s3_fiber_spill3

    .align 4
    .type s3_fiber_spill4, @function
s3_fiber_spill4:
    entry a1, 48
    movi a4, 0
    movi a8, 0
    movi a12, 0
    retw
    .size s3_fiber_spill4, .-s3_fiber_spill4

/* Return target of a new fiber's first resume. The underflow handler
 * has loaded a0 = 0, a1 and a2 = the fiber. Enter C with call4. */
    .align 4
    .global s3_fiber_landing
    .type s3_fiber_landing, @function
s3_fiber_landing:
    mov a6, a2
    movi a3, s3_fiber_main
    callx4 a3
    ill
    .size s3_fiber_landing, .-s3_fiber_landing

/* Test probe: spill like a switch, then report whether the current
 * frame is the only one left in the register file. */
    .align 4
    .global s3_fiber_spill_probe
    .type s3_fiber_spill_probe, @function
s3_fiber_spill_probe:
    entry a1, 48
    call12 s3_fiber_spill1
    rsr.windowstart a3
    rsr.windowbase a4
    movi a5, 1
    ssl a4
    sll a5, a5
    movi a2, 0
    bne a3, a5, 1f
    movi a2, 1
1:  retw
    .size s3_fiber_spill_probe, .-s3_fiber_spill_probe
