/* start.S calls probe. The ROM's register frames are still marked live at
 * that point, and a window overflow would spill them to the ROM's stack,
 * which is one of the ranges under test. Forget every older frame, give
 * this one a caller's stack pointer for its own spill and never return. */
    .section .text.probe,"ax"
    .literal_position
    .align 4
    .global probe
    .type probe, @function
probe:
    entry a1, 48
    rsr.windowbase a2
    ssl a2
    movi a3, 1
    sll a3, a3
    wsr.windowstart a3
    rsync
    /* The frame above is this one's top, as if _start had spilled. */
    addi a2, a1, 48
    addi a3, a1, -12
    s32i a2, a3, 0
    memw
    call8 ram_map_main
.Ldone:
    j .Ldone
    .size probe, .-probe
