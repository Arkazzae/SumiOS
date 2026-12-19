/* a2: halfword-aligned destination, a3: at least 8 pixels, a4: RGB565
 * or four equal nibbles. No vector load/store crosses the supplied span. */
    .section .text.gfx_fill16, "ax"
    .align 4
    .global gfx_fill16
    .type gfx_fill16, @function
gfx_fill16:
    entry a1, 32
    s32i a4, a1, 0
    neg a5, a2
    extui a5, a5, 1, 3
    ee.vldbc.16 q0, a1
    sub a3, a3, a5
    loopnez a5, .Laligned
    s16i a4, a2, 0
    addi a2, a2, 2
.Laligned:
    srli a5, a3, 3
    extui a3, a3, 0, 3
    loopnez a5, .Ltail
    ee.vst.128.ip q0, a2, 16
.Ltail:
    loopnez a3, .Ldone
    s16i a4, a2, 0
    addi a2, a2, 2
.Ldone:
    retw
    .size gfx_fill16, . - gfx_fill16
