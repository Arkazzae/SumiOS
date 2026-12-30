@ Sun Run, an original ARM7TDMI cartridge. Fly through nine crystals in a row.
.syntax unified
.cpu arm7tdmi
.arm
.section .text
cart:
    b boot
    .org 0xa0
    .ascii "SUN RUN     SRUN00"
    .byte 0x96
    .org 0xc0
boot:
    mov r4, #0x04000000
    mov r5, #0x07000000
    mov r0, #512
    mov r1, #0
hide:
    strh r0, [r5, r1]
    add r1, r1, #8
    cmp r1, #1024
    blo hide

    @ DMA3 streams the palette, tiles, screen maps and sprite tiles.
    add r7, r4, #0xd4
    adr r6, transfers
    mov r8, #5
copy:
    ldmia r6!, {r0-r2}
    stmia r7, {r0-r2}
    nop
    nop
    subs r8, r8, #1
    bne copy
    ldr r0, =0x03007ffc
    adr r1, irq
    str r1, [r0]
    mov r1, #8
    strh r1, [r4, #4]
    mov r1, #1
    str r1, [r4, #0x200]
    str r1, [r4, #0x208]
    ldr r1, =0x1c01
    strh r1, [r4, #8]
    ldr r1, =0x1140
    strh r1, [r4]
    adr r0, title
    add r0, r0, #1
    bx r0
irq:
    mov r1, #1
    add r2, r0, #0x200
    strh r1, [r2, #2]
    ldr r2, =0x03007ff8
    strh r1, [r2]
    bx lr
.ltorg
transfers:
    .word 0x08000000+colors-cart,0x05000000,0x84000008
    .word 0x08000000+colors-cart,0x05000200,0x84000008
    .word 0x08000000+tiles-cart,0x06000000,0x84000000+(maps-tiles)/4
    .word 0x08000000+maps-cart,0x0600e000,0x84000800
    .word 0x08000000+objects-cart,0x06010000,0x84000000+(end-objects)/4

.thumb
.balign 4
title:
    ldr r0, =0x04000008
    ldr r1, =0x1c01
    strh r1, [r0]
    movs r1, #2
    lsls r1, r1, #8
    strh r1, [r5, #16]
    movs r6, #0
    movs r7, #72
    ldr r0, =0x4023
    strh r0, [r5, #2]
    ldr r0, =0x40b8
    strh r0, [r5, #10]
    movs r0, #4
    strh r0, [r5, #12]
    movs r0, #72
    strh r0, [r5]
    strh r0, [r5, #8]
    ldr r4, =0x04000130
wait_start:
    swi 5
    ldrh r0, [r4]
    movs r1, #9
    ands r0, r1
    cmp r0, #9
    beq wait_start

    ldr r0, =0x04000008
    ldr r1, =0x1d01
    strh r1, [r0]
    movs r0, #9
    strh r0, [r5, #16]
    movs r0, #43
    strh r0, [r5, #18]
    movs r0, #8
    strh r0, [r5, #20]
new_gem:
    movs r2, #232
    movs r3, #47
    muls r3, r6
    adds r3, #26
wrap_y:
    cmp r3, #108
    blo loop
    subs r3, #95
    b wrap_y
loop:
    swi 5
    ldrh r0, [r4]
    movs r1, #64
    tst r0, r1
    bne down
    cmp r7, #14
    bls down
    subs r7, #2
down:
    movs r1, #128
    tst r0, r1
    bne move
    cmp r7, #116
    bhs move
    adds r7, #2
move:
    strh r7, [r5]
    subs r2, #2
    ldr r0, =0x4000
    adds r0, r0, r2
    strh r0, [r5, #10]
    strh r3, [r5, #8]
    cmp r2, #36
    bne loop
    subs r0, r7, r3
    adds r0, #12
    cmp r0, #24
    bhi lost
    adds r6, #1
    adds r0, r6, #0
    adds r0, #8
    strh r0, [r5, #20]
    cmp r6, #9
    blo new_gem
    ldr r1, =0x1f01
    b finish
lost:
    ldr r1, =0x1e01
finish:
    ldr r0, =0x04000008
    strh r1, [r0]
    movs r1, #2
    lsls r1, r1, #8
    strh r1, [r5, #8]
    strh r1, [r5]
    movs r1, #9
released:
    swi 5
    ldrh r0, [r4]
    ands r0, r1
    cmp r0, #9
    bne released
restart:
    swi 5
    ldrh r0, [r4]
    ands r0, r1
    cmp r0, #9
    beq restart
    b title
.ltorg
.balign 4
colors: .incbin "colors.bin"
tiles: .incbin "tiles.bin"
maps: .incbin "maps.bin"
objects: .incbin "objects.bin"
end:
