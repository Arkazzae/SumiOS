/* Exactly 1536 bytes, disjoint, both pointers aligned to 16. */
    .text
    .align 4
    .global copy_s3
    .type copy_s3,@function
copy_s3:
    entry a1, 32
    movi a4, 24
    loop a4, .Lend
    ee.vld.128.ip q0, a3, 16
    ee.vld.128.ip q1, a3, 16
    ee.vld.128.ip q2, a3, 16
    ee.vld.128.ip q3, a3, 16
    ee.vst.128.ip q0, a2, 16
    ee.vst.128.ip q1, a2, 16
    ee.vst.128.ip q2, a2, 16
    ee.vst.128.ip q3, a2, 16
.Lend:
    retw
    .size copy_s3, . - copy_s3
