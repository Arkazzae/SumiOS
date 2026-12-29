/* CPU1's first instructions while it sends pictures, and the two ways that a
 * picture moves: a copy by rows, and eight columns at a time out of the copy.
 * send.c has both in C too. */
#include "core1.h"

#define SHARED 64       /* of ram_core1, send.c. Behind it 64 bytes that are watched. */

/* Where the ROM of CPU1 calls, with a stack of the ROM's. It gets the stack
 * behind the watched bytes and the system's vectors (idle.S), which know what
 * to do with a fault of CPU1. Its caches stay shut. */
    .section .text.s3_send_entry,"ax"
    .align 4
    .literal_position
    .global s3_send_entry
    .type s3_send_entry, @function
s3_send_entry:
    entry a1, 32
    rsil a2, 5
    rsr.windowbase a4
    movi a5, 1
    ssl a4
    sll a5, a5
    wsr.windowstart a5
    rsync
    movi a2, idle_vectors
    wsr.vecbase a2
    movi a2, 0
    wsr.intenable a2
    movi a2, 8                  /* The vector unit. */
    wsr.cpenable a2
    movi a2, ram_core1 + SHARED
    wsr.dbreaka0 a2
    movi a2, 1                  /* A store into these 64 bytes, as guard.c. */
    slli a2, a2, 31
    wsr.dbreakc0 a2
    isync
    movi a0, 0
    movi a3, ram_core1_end
    addi a1, a3, -64
    addi a4, a1, -12
    s32i a3, a4, 0
    movi a2, 0x40025            /* WOE, UM, level 5 */
    wsr.ps a2
    rsync
    movi a8, s3_send_core1
    callx8 a8
    .size s3_send_entry, .-s3_send_entry

/* void s3_send_turn(const uint16_t *in, unsigned columns, uint16_t *out, unsigned stride, unsigned blocks) */
    .section .text.s3_send_turn,"ax"
#define TRANSPOSE s3_send_turn
#include "../../components/gfx/src/transpose_s3.S"

/* void s3_send_copy(const uint16_t *from, void *to, unsigned rows, unsigned columns)
 * Out of a frame 240 columns wide, rows closed up. 16 columns at a time from top to
 * bottom, so `columns` is a multiple of that. No load is used right after it. */
    .section .text.s3_send_copy,"ax"
    .align 4
    .global s3_send_copy
    .type s3_send_copy, @function
s3_send_copy:
    entry a1, 32
    slli a6, a5, 1
    addi a6, a6, -16
    movi a7, 480 - 16
    srli a5, a5, 4
.Lnext:
    mov a8, a2
    mov a9, a3
    loop a4, .Lrow
    ee.vld.128.ip q0, a8, 16
    ee.vld.128.xp q1, a8, a7
    ee.vst.128.ip q0, a9, 16
    ee.vst.128.xp q1, a9, a6
.Lrow:
    addi a2, a2, 32
    addi a3, a3, 32
    addi a5, a5, -1
    bnez a5, .Lnext
    retw
    .size s3_send_copy, .-s3_send_copy
