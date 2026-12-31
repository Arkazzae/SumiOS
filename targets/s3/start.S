    .section .text.boot,"ax"
    .align 4
    .global _start
_start:
    rsr.ccount a10
    rsil a2, 5
    movi a1, stack_top
    /* No caller owns this frame. The window overflow handler stores four
     * registers through the saved SP below it, the first time calls go about
     * eight deep. In the RAM of a download that word is whatever was there. */
    movi a0, 0
    mov a3, a1
    addi a1, a1, -64
    addi a2, a1, -12
    s32i a3, a2, 0
    memw
    /* CP0 is the single precision FPU, which only the foreground app uses. CP3
     * is the vector unit, which every fill of the screen uses. The emulator
     * runs vector instructions with CP3 off too: only the chip faults. */
    movi a2, 9
    wsr.cpenable a2
    rsync
    movi a2, bss_start
    movi a3, bss_end
    movi a4, 0
.Lzero:
    s32i a4, a2, 0
    addi a2, a2, 4
    bltu a2, a3, .Lzero
#ifdef S3_RAM_PLAN
    /* A start that is the guest's ends here (guest/start.h). */
    mov a5, a10
    call8 s3_guest_boot
    mov a10, a5
    /* Cache sizes and the planned buffers (ram_start.c). probe takes the
     * start's cycle count in a10, which a call8 does not keep. */
    mov a5, a10
    call8 s3_ram_start
    /* The code of SRAM0: nothing of it may run before this. */
    call8 s3_sram0_load
    mov a10, a5
#endif
#ifdef S3_MAPPED
    /* probe runs from flash, out of call8's reach. Its address gets a pool of
     * its own here: one more word before _start would move the entry that the
     * loader knows. */
    j .Lpool
    .literal_position
    .align 4
.Lpool:
#endif
    call8 probe
.Lidle:
    j .Lidle
    /* ramcheck.py reads what runs before the copy. */
    .type _start, @function
    .size _start, . - _start

#ifdef S3_MAPPED
    /* The packer fills the size and SHA-256 before sealing the RAM image. */
    .section .mapped,"a"
    .ascii "S3MAP001"
    .space 36
#ifdef S3_RAM_PLAN
    /* Loaded anew, never inherited from RTC memory. See boot/loader/pick.h. */
    .ascii "S3PICK01"
    .global s3_boot_pick
s3_boot_pick:
    .long 0
#endif
#endif
