/* gfx_white for the ESP32-S3. white.h says what it does, white.c is the same in C, and
 * tests/test_white.c holds a model of this file, instruction by instruction.
 *
 * Works on blocks of 8 columns by 8 rows. The eight words of the layer that cover a block are
 * loaded first, and a block without white costs nothing more. Otherwise two unzips sort their
 * bytes so that each register holds one byte of every row, and a zip with zero makes those bytes
 * indices. A byte is two pixels side by side, so a table gives both their weights in one load.
 * Eight loads give the weights of two columns, rows 0 to 3 in one register and 4 to 7 in another,
 * and one more unzip parts them into the two columns.
 *
 * A pixel is turned around, split into red with blue and green, scaled with ee.vmul.u16, merged
 * and turned back, which is gfx_white565:
 *
 *     p = ~p    s = p & 0xf81f    p = p ^ s    s = s * k >> 6    p = p * k >> 6
 *     s = s ^ p    s = s & 0xf81f    s = s ^ p    s = ~s
 *
 * k is 64 minus the weight. 64 keeps the pixel, so the row after the last one is given a word of
 * zeros and stays as it is. No instruction reads the result of a load or a multiplication right
 * before it, so nothing waits. Two columns take 31 instructions. */

#define ROW    120                      /* bytes from one row of the layer to the next */
#define COLUMN 272                      /* bytes from one column to the next */

#define w      a2                       /* the layer at row 0 of this block */
#define blocks a3                       /* blocks of 8 columns left */
#define left   a4                       /* blocks of 8 rows left in this column */
#define out    a5                       /* column 0 of this block, row 0 */
#define table  a6
#define t      a7
#define r0     a8                       /* the words of the layer for rows 0 to 7 */
#define r1     a9
#define r2     a10
#define r3     a11
#define r4     a12
#define r5     a13
#define r6     a14
#define r7     a15
#define load   a8                       /* the next column to load and to store */
#define store  a9

#define in0    q0                       /* indices of columns 0 and 1, rows 0 to 7 */
#define in1    q2                       /* columns 2 and 3 */
#define in2    q1                       /* columns 4 and 5 */
#define in3    q0                       /* columns 6 and 7 */
#define mask   q3                       /* 0xf81f in every lane */
#define low    q4                       /* k of rows 0 to 3, then of the first column */
#define high   q5                       /* rows 4 to 7, then the second column */
#define p      q6
#define s      q7

    .section .rodata.gfx_white, "a"
    .align  4
/* Byte b of the layer is two pixels. Entry b holds k of the first in its low half, of the second
 * in its high half. */
weights:
    .set    b, 0
    .rept   256
    .word   (64 - (((b & 15) * 4) + (((b & 15) >> 3) * 3))) | ((64 - (((b >> 4) * 4) + ((b >> 7) * 3))) << 16)
    .set    b, b + 1
    .endr
    .word   0                           /* the row after the last one */
    .short  0xf81f

.macro  split
    ee.notq         p, p
    ee.andq         s, p, mask
    ee.xorq         p, p, s
.endm

.macro  scale k
    ee.vmul.u16     s, s, \k
    ee.vmul.u16     p, p, \k
.endm

.macro  weight to, in, lane, index
    ee.ldxq.32      \to, \in, table, \lane, \index
.endm

/* Two columns. `low` and `high` hold k of rows 0 to 3 and 4 to 7 of both, `in` the indices of the
 * next two. Their loads fill the gaps. */
.macro  pair in
    ee.vld.128.ip   p, load, COLUMN
    ee.vunzip.16    low, high
    split
    scale           low
    weight          low, \in, 0, 0
    ee.xorq         s, s, p
    weight          low, \in, 1, 1
    ee.andq         s, s, mask
    ee.xorq         s, s, p
    weight          low, \in, 2, 2
    ee.notq         s, s
    ee.vst.128.ip   s, store, COLUMN
    ee.vld.128.ip   p, load, COLUMN
    weight          low, \in, 3, 3
    split
    scale           high
    weight          high, \in, 0, 4
    ee.xorq         s, s, p
    weight          high, \in, 1, 5
    ee.andq         s, s, mask
    ee.xorq         s, s, p
    weight          high, \in, 2, 6
    ee.notq         s, s
    weight          high, \in, 3, 7
    ee.vst.128.ip   s, store, COLUMN
.endm

    .section .iram1.text, "ax"
    .align  4
    .global gfx_white
    .type   gfx_white, @function
gfx_white:
    entry   a1, 32
    srli    a3, a3, 1
    add     w, a2, a3
    srli    blocks, a4, 3
    beqz    blocks, .Ldone
    movi    t, 6
    wsr.sar t
    movi    table, weights
    addmi   t, table, 1024
    addi    t, t, 4
    ee.vldbc.16     mask, t
#ifdef SUMI_TEST_LDXQ
    /* Only the emulator benchmark probes for an indexed-load bias. */
    movi    t, bench_ldxq_adjust
    l32i    t, t, 0
    add     table, table, t
#endif
.Lcolumns:
    movi    left, 17
.Lrows:
#ifdef SUMI_TEST_LDXQ
    movi    t, weights + 1024           /* scalar loads have no bias */
#else
    addmi   t, table, 1024              /* the word of zeros */
#endif
    addi    left, left, -1
    addmi   r7, w, 7 * ROW - 72
    addi    r7, r7, 72
    moveqz  r7, t, left                 /* the last block has no row 7 */
    l32i    r0, w, 0
    l32i    r1, w, ROW
    l32i    r2, w, 2 * ROW
    l32i    r3, w, 3 * ROW
    l32i    r4, w, 4 * ROW
    l32i    r5, w, 5 * ROW
    l32i    r6, w, 6 * ROW
    l32i    r7, r7, 0
    or      t, r0, r1
    or      t, t, r2
    or      t, t, r3
    or      t, t, r4
    or      t, t, r5
    or      t, t, r6
    or      t, t, r7
    bnez    t, .Lwhite
    addmi   w, w, 8 * ROW + 64
    addi    w, w, -64
    addi    out, out, 16
    bnez    left, .Lrows
.Lnext:
    addmi   w, w, -17 * 8 * ROW - 64    /* back to row 0, 8 columns on */
    addi    w, w, 64 + 4
    addmi   out, out, 8 * COLUMN - 17 * 16 - 112
    addi    out, out, 112
    addi    blocks, blocks, -1
    bnez    blocks, .Lcolumns
.Ldone:
    retw

.Lwhite:
    ee.movi.32.q    in0, r0, 0
    ee.movi.32.q    in0, r1, 1
    ee.movi.32.q    in0, r2, 2
    ee.movi.32.q    in0, r3, 3
    ee.movi.32.q    in2, r4, 0
    ee.movi.32.q    in2, r5, 1
    ee.movi.32.q    in2, r6, 2
    ee.movi.32.q    in2, r7, 3
    ee.vunzip.8     in0, in2            /* bytes 0 and 2 of every row, then 1 and 3 */
    ee.vunzip.8     in0, in2            /* byte 0 then 1 of every row, then 2 and 3 */
    ee.zero.q       in1
    ee.vzip.8       in0, in1
    weight          low, in0, 0, 0
    weight          low, in0, 1, 1
    weight          low, in0, 2, 2
    weight          low, in0, 3, 3
    weight          high, in0, 0, 4
    weight          high, in0, 1, 5
    weight          high, in0, 2, 6
    weight          high, in0, 3, 7
    ee.zero.q       in3
    ee.vzip.8       in2, in3
    mov     load, out
    mov     store, out
    pair    in1
    pair    in2
    pair    in3
    /* The last two columns, with the steps to the next block in the gaps. */
    ee.vld.128.ip   p, load, COLUMN
    ee.vunzip.16    low, high
    split
    scale           low
    addmi   w, w, 8 * ROW + 64
    ee.xorq         s, s, p
    ee.andq         s, s, mask
    ee.xorq         s, s, p
    ee.notq         s, s
    ee.vst.128.ip   s, store, COLUMN
    ee.vld.128.ip   p, load, COLUMN
    addi    w, w, -64
    split
    scale           high
    addi    out, out, 16
    ee.xorq         s, s, p
    ee.andq         s, s, mask
    ee.xorq         s, s, p
    ee.notq         s, s
    ee.vst.128.ip   s, store, COLUMN
    bnez    left, .Lrows
    j       .Lnext
    .size   gfx_white, . - gfx_white
