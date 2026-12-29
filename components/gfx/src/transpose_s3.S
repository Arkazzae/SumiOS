/* gfx_transpose for the ESP32-S3. transpose.h says what it does, transpose.c is the same in C.
 *
 * Works on blocks of 8 x 8 pixels. Rows 0 to 7 are loaded into q0 to q7 and zipped three times. Then
 * q0 to q7 hold columns 0 to 7:
 *
 *     zip (0,4) (1,5) (2,6) (3,7)    zip (0,2) (4,6) (1,3) (5,7)    zip (0,1) (2,3) (4,5) (6,7)
 *
 * A loaded register can be used one instruction later without waiting, so loads and zips are mixed. A block
 * is 29 instructions without a stall, about half a cycle per pixel.
 *
 * The vector unit rounds addresses down to 16 bytes without an error, so alignment is up to the caller.
 *
 * targets/s3/send_s3.S includes this file for a second copy, under the name TRANSPOSE. That one gets the
 * bytes from one row to the next in a5 and the blocks of 8 rows in a6. */

#define ROW    480                      /* bytes from one row to the next */
#define COLUMN 272                      /* bytes from one column to the next */

#define in     a2                       /* next row to load */
#define count  a3                       /* blocks of 8 columns left */
#define out    a4                       /* next column to store */
#define row    a5
#define column a6
#define back   a7                       /* from after the last column to the first one, 8 rows down */
#define first  a8                       /* top of this block of columns */
#define below  a9
#define next   a10

#ifndef TRANSPOSE
#define TRANSPOSE gfx_transpose
    .section .iram1.text, "ax"
#else
#define blocks a12
#endif
    .align  4
    .global TRANSPOSE
    .type   TRANSPOSE, @function
TRANSPOSE:
    entry   a1, 32
    srli    count, count, 3
    beqz    count, .Ldone
#ifdef blocks
    mov     blocks, a6
#else
    movi    row, ROW
#endif
    movi    column, COLUMN
    movi    back, 16 - 8 * COLUMN
    movi    next, 8 * COLUMN
.Lcolumns:
    mov     first, in
    mov     below, out
#ifdef blocks
    mov     a11, blocks
#else
    movi    a11, 136 / 8
#endif
    loop    a11, .Lblock_end
    ee.vld.128.xp   q0, in, row
    ee.vld.128.xp   q1, in, row
    ee.vld.128.xp   q2, in, row
    ee.vld.128.xp   q3, in, row
    ee.vld.128.xp   q4, in, row
    ee.vld.128.xp   q5, in, row
    ee.vzip.16      q0, q4
    ee.vld.128.xp   q6, in, row
    ee.vzip.16      q1, q5
    ee.vld.128.xp   q7, in, row
    ee.vzip.16      q2, q6
    ee.vzip.16      q3, q7
    ee.vzip.16      q0, q2
    ee.vzip.16      q4, q6
    ee.vzip.16      q1, q3
    ee.vzip.16      q5, q7
    ee.vzip.16      q0, q1
    ee.vst.128.xp   q0, out, column
    ee.vst.128.xp   q1, out, column
    ee.vzip.16      q2, q3
    ee.vst.128.xp   q2, out, column
    ee.vst.128.xp   q3, out, column
    ee.vzip.16      q4, q5
    ee.vst.128.xp   q4, out, column
    ee.vst.128.xp   q5, out, column
    ee.vzip.16      q6, q7
    ee.vst.128.xp   q6, out, column
    ee.vst.128.xp   q7, out, column
    add             out, out, back
.Lblock_end:
    addi    in, first, 16
    add     out, below, next
    addi    count, count, -1
    bnez    count, .Lcolumns
.Ldone:
    retw
    .size   TRANSPOSE, . - TRANSPOSE
