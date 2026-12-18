/* gfx_dim for the ESP32-S3. As in gfx_scale565, the six bits between red and blue
 * leave room for the product of blue and keep. Green is scaled on its own.
 * The two halves of a group are interleaved so nothing waits on a load or multiply. */

    .section .text.gfx_dim, "ax"
    .align  4
    .global gfx_dim
    .type   gfx_dim, @function
gfx_dim:
    entry   a1, 32
    s32i    a4, a1, 0                   /* keep */
    movi    a5, -2017                   /* 0xf81f in the low half */
    s32i    a5, a1, 4
    addi    a5, a1, 4
    movi    a6, 6
    wsr.sar a6
    ee.vldbc.16     q0, a1
    ee.vldbc.16     q1, a5              /* red and blue */
    mov             a6, a2              /* store where the group was read */
    ee.notq         q2, q1              /* green */
    loopnez         a3, .Lend
    ee.vld.128.ip   q3, a2, 16
    ee.vld.128.ip   q5, a2, 16
    ee.andq         q4, q3, q2
    ee.andq         q6, q5, q2
    ee.andq         q3, q3, q1
    ee.andq         q5, q5, q1
    ee.vmul.u16     q4, q4, q0
    ee.vmul.u16     q6, q6, q0
    ee.vmul.u16     q3, q3, q0
    ee.vmul.u16     q5, q5, q0
    ee.andq         q4, q4, q2
    ee.andq         q6, q6, q2
    ee.andq         q3, q3, q1
    ee.andq         q5, q5, q1
    ee.orq          q3, q3, q4
    ee.orq          q5, q5, q6
    ee.vst.128.ip   q3, a6, 16
    ee.vst.128.ip   q5, a6, 16
.Lend:
    retw
    .size   gfx_dim, . - gfx_dim
