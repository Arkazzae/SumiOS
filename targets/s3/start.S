    .section .text.boot,"ax"
    .align 4
    .global _start
_start:
    rsr.ccount a10
    rsil a2, 5
    movi a1, stack_top
#ifdef S3_COLD_BOOT
    /* No caller owns this frame. Provide a saved SP for the ROM's first
     * window overflow handler to spill through after switching stacks. */
    movi a0, 0
    mov a3, a1
    addi a1, a1, -64
    addi a2, a1, -12
    s32i a3, a2, 0
    memw
#ifdef S3_BOOT_APPS
    /* CP0 is the single precision FPU. Only the foreground app uses it. */
    movi a2, 1
    wsr.cpenable a2
    rsync
#endif
#endif
    movi a2, bss_start
    movi a3, bss_end
    movi a4, 0
.Lzero:
    s32i a4, a2, 0
    addi a2, a2, 4
    bltu a2, a3, .Lzero
    call8 probe
.Lidle:
    j .Lidle

#ifdef S3_MAPPED
    /* The packer fills the size and SHA-256 before sealing the RAM image. */
    .section .mapped,"a"
    .ascii "S3MAP001"
    .space 36
#endif
