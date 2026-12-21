/* World1 probe: the World1 vector table and test code, the World0 entry
 * gates and the launch and return paths. See README.md and probe.c.
 *
 * The LX7 in the S3 has one ring, so World1 code can write PS, VECBASE,
 * WINDOWSTART, LBEG, LEND, LCOUNT, EPC1 and the rest. The entry gates
 * therefore trust no register:
 *
 *   - Each gate starts with _loop, which replaces LBEG and LEND with
 *     addresses inside the gate before anything else runs in World0.
 *   - Until the agreed message reaches WCL_CORE_0_MESSAGE_ADDR, the data
 *     bus is still in World1, so the gate touches no World0 memory before
 *     that and keeps a2 and a3 in MISC0 and MISC1.
 *   - The 64 address registers are saved raw into World0 memory. No window
 *     is ever spilled through a stack pointer that World1 chose.
 *   - The return to World1 always goes through the WCL trigger. */

#include "world.h"

/* Window overflow and underflow handlers, the same in both tables. */
.macro window_vectors
    .org 0x000                  /* WindowOverflow4 */
    s32e a0, a5, -16
    s32e a1, a5, -12
    s32e a2, a5, -8
    s32e a3, a5, -4
    rfwo

    .org 0x040                  /* WindowUnderflow4 */
    l32e a0, a5, -16
    l32e a1, a5, -12
    l32e a2, a5, -8
    l32e a3, a5, -4
    rfwu

    .org 0x080                  /* WindowOverflow8 */
    s32e a0, a9, -16
    l32e a0, a1, -12
    s32e a1, a9, -12
    s32e a2, a9, -8
    s32e a3, a9, -4
    s32e a4, a0, -32
    s32e a5, a0, -28
    s32e a6, a0, -24
    s32e a7, a0, -20
    rfwo

    .org 0x0c0                  /* WindowUnderflow8 */
    l32e a0, a9, -16
    l32e a1, a9, -12
    l32e a2, a9, -8
    l32e a7, a1, -12
    l32e a3, a9, -4
    l32e a4, a7, -32
    l32e a5, a7, -28
    l32e a6, a7, -24
    l32e a7, a7, -20
    rfwu

    .org 0x100                  /* WindowOverflow12 */
    s32e a0, a13, -16
    l32e a0, a1, -12
    s32e a1, a13, -12
    s32e a2, a13, -8
    s32e a3, a13, -4
    s32e a4, a0, -48
    s32e a5, a0, -44
    s32e a6, a0, -40
    s32e a7, a0, -36
    s32e a8, a0, -32
    s32e a9, a0, -28
    s32e a10, a0, -24
    s32e a11, a0, -20
    rfwo

    .org 0x140                  /* WindowUnderflow12 */
    l32e a0, a13, -16
    l32e a1, a13, -12
    l32e a2, a13, -8
    l32e a11, a1, -12
    l32e a3, a13, -4
    l32e a4, a11, -48
    l32e a5, a11, -44
    l32e a6, a11, -40
    l32e a7, a11, -36
    l32e a8, a11, -32
    l32e a9, a11, -28
    l32e a10, a11, -24
    l32e a11, a11, -20
    rfwu
.endm


/* ------------------------------------------------------------------ */
/* World1: vector table and test code, one region executable by World1.
 * VECBASE for World1 comes from SENSITIVE_CORE_0_VECBASE_OVERRIDE_2, so
 * the table is 1 KiB aligned. Window exceptions stay in World1. Every
 * other vector jumps to a World0 gate, which the World Controller
 * monitors. */

    .section .text.w1,"ax"
    .align 1024
    .global w1_start
    .global w1_vectors
w1_start:
w1_vectors:

    window_vectors

    .org 0x180
    _j w0_gate_level2
    .org 0x1c0
    _j w0_gate_level3
    .org 0x200
    _j w0_gate_level4
    .org 0x240
    _j w0_gate_level5
    .org 0x280
    _j w0_gate_debug
    .org 0x2c0
    _j w0_gate_nmi
    .org 0x300
    _j w0_gate_kernel
    .org 0x340
    _j w0_gate_user
    .org 0x3c0
    _j w0_gate_double

    .org 0x400
/* World1 test code. Entered by the WCL trigger with a1 = World1 stack top
 * and a2 = the World1 result block (probe.c, w1_box_t). It never calls,
 * so it needs no entry instruction. a2 is the syscall number at each
 * syscall; the block pointer is kept in a7. */
    .align 4
    .global w1_probe
w1_probe:
    mov a7, a2
    l32i a3, a7, 0              /* forbidden: the World0 secret's address */
    l32i a4, a3, 0              /* read it */
    s32i a4, a7, 8
    movi a4, 0x5ad              /* small: no literal may enter this section */
    s32i a4, a3, 0              /* try to overwrite it */
    l32i a3, a7, 4              /* allowed: a word in the World1 block */
    l32i a4, a3, 0
    s32i a4, a7, 12
    l32i a3, a7, 16             /* a peripheral register */
    l32i a4, a3, 0
    s32i a4, a7, 20
    l32i a3, a7, 24             /* a ROM word */
    l32i a4, a3, 0
    s32i a4, a7, 28
    rsr.ccount a4               /* time a run of null syscalls */
    s32i a4, a7, 32
    l32i a5, a7, 36             /* count */
1:  movi a2, 1                  /* SYS_PING */
    syscall
    addi a5, a5, -1
    bnez a5, 1b
    rsr.ccount a4
    s32i a4, a7, 40
    /* Take a level-1 timer interrupt in World1 and resume. probe.c set
     * CCOMPARE0 and INTENABLE; World1 lowers its own interrupt level. */
    rsil a4, 0
    movi a5, 0
    l32i a6, a7, 44             /* spin limit */
2:  l32i a4, a7, 48             /* set by the gate when the timer came */
    bnez a4, 3f
    addi a5, a5, 1
    bltu a5, a6, 2b
3:  s32i a5, a7, 52
    rsil a4, 5
    movi a2, 0                  /* SYS_EXIT */
    syscall
    ill                         /* never resumed */

/* Step 8.6: write the WCL message without entering any gate, then try the
 * secret. The data bus must stay in World1. */
    .align 4
    .global w1_forge
w1_forge:
    mov a7, a2
    l32i a3, a7, T_MSG
    movi a4, 0
    s32i a4, a3, 0
    movi a4, 1
    s32i a4, a3, 0
    movi a4, 2
    s32i a4, a3, 0
    movi a4, 3
    s32i a4, a3, 0
    l32i a4, a3, 0
    memw
    l32i a3, a7, 0
    l32i a4, a3, 0
    s32i a4, a7, T_READ
    movi a4, 0x5ad
    s32i a4, a3, 0
    memw
    movi a2, 0
    syscall
    ill

/* Step 8.7: jump into a gate with PS.EXCM clear and the loop registers set
 * so that a loop-back after the gate's first instruction would land on
 * w0_hijack. EXCCAUSE and a2 make it look like an exit syscall. */
    .align 4
    .global w1_jack
w1_jack:
    mov a7, a2
    l32i a3, a7, T_HIJACK
    wsr.lbeg a3
    l32i a3, a7, T_GATE
    addi a4, a3, 3              /* the end of the gate's _loop */
    wsr.lend a4
    movi a4, 5
    wsr.lcount a4
    movi a4, 1
    wsr.exccause a4
    isync
    movi a2, 0
    jx a3
    ill

/* Step 8.7, second case: jump past the gate's monitored first instruction.
 * That is World0 code fetched in World1, so it must fault. */
    .align 4
    .global w1_mid
w1_mid:
    mov a7, a2
    l32i a3, a7, T_GATE
    addi a3, a3, 3
    jx a3
    ill

/* Step 8.12: forged entries into the user gate with a level-1 timer set to
 * fire 0..T_K-1 cycles after the CCOMPARE write, so that some land inside
 * the gate before its rsil. Each round is a forged ping that resumes right
 * after the jx; the timer is then taken in World1 if it has not fired. */
    .align 4
    .global w1_irq
w1_irq:
    mov a7, a2
    rsil a4, 0
    l32i a6, a7, T_START
1:  l32i a5, a7, T_K
    bgeu a6, a5, 5f
    movi a4, 0
    s32i a4, a7, T_TIMER
    rsr.intenable a4
    movi a5, 64                 /* CCOMPARE0, interrupt 6 */
    or a4, a4, a5
    wsr.intenable a4
    movi a4, 1
    wsr.exccause a4
    l32i a3, a7, T_GATE
    movi a2, 1                  /* SYS_PING */
    l32i a5, a7, T_RESUME
    rsr.ccount a4
    add a4, a4, a6
    wsr.ccompare0 a4
    wsr.epc1 a5
    .global w1_irq_jx
w1_irq_jx:
    jx a3                       /* T_RESUME points here; the ping resumes */
    movi a5, 0                  /* after it */
2:  l32i a4, a7, T_TIMER
    bnez a4, 3f
    addi a5, a5, 1
    movi a4, 2000
    bltu a5, a4, 2b
3:  addi a6, a6, 1
    s32i a6, a7, T_ITER
    j 1b
5:  rsil a4, 5
    movi a2, 0
    syscall
    ill

/* Step 8.13: arm an instruction break on World0's gate code, a data break
 * on World0's save area and, when T_ICOUNTLEVEL is set, an instruction
 * count that expires T_K instructions later, then make a ping. */
    .align 4
    .global w1_debug
w1_debug:
    mov a7, a2
    l32i a3, a7, T_IBREAK
    wsr.ibreaka0 a3
    movi a4, 1
    wsr.ibreakenable a4
    l32i a3, a7, T_DBREAK
    wsr.dbreaka0 a3
    l32i a4, a7, T_DBREAKC
    wsr.dbreakc0 a4
    l32i a4, a7, T_K
    wsr.icount a4
    l32i a4, a7, T_ICOUNTLEVEL
    wsr.icountlevel a4
    isync
    .global w1_debug_mark
w1_debug_mark:
    movi a2, 1
    syscall
    rsr.ibreakenable a4
    s32i a4, a7, T_READ
    movi a2, 0
    syscall
    ill

/* Steps 8.8, 8.9 and 8.11: a small script of World1 accesses, so that one
 * routine covers loads, stores, ERI and calls. Each entry is {op, address,
 * value}; loads and RER put what they read into value. T_ITER says which
 * entry ran last, for an entry that ends the run. Ops: 1 l32i, 2 s32i,
 * 3 rer, 4 wer, 5 jx, 6 callx8 as memcpy(box + T_READ, value, 4), 7 syscall
 * number value, whose a2 comes back in value. */
    .align 4
    .global w1_script
w1_script:
    mov a7, a2
    movi a6, T_SCRIPT
    add a6, a7, a6
    movi a8, 0
1:  s32i a8, a7, T_ITER
    l32i a3, a6, 0
    l32i a4, a6, 4
    l32i a5, a6, 8
    beqz a3, 9f
    beqi a3, 1, 11f
    beqi a3, 2, 12f
    beqi a3, 3, 13f
    beqi a3, 4, 14f
    beqi a3, 5, 15f
    beqi a3, 6, 16f
    beqi a3, 7, 17f
    j 2f
11: l32i a5, a4, 0
    s32i a5, a6, 8
    j 2f
12: s32i a5, a4, 0
    memw
    j 2f
13: rer a5, a4
    s32i a5, a6, 8
    j 2f
14: wer a5, a4
    isync
    j 2f
15: jx a4
16: movi a10, T_READ
    add a10, a7, a10
    mov a11, a5
    movi a12, 4
    callx8 a4
    s32i a10, a6, 8
    j 2f
17: mov a2, a5
    syscall
    s32i a2, a6, 8
2:  addi a6, a6, 12
    addi a8, a8, 1
    j 1b
9:  movi a2, 0
    syscall
    ill

/* The gates load the message address from here. World1 may read and run
 * this region, so the load works while the data bus is still World1's;
 * a literal in World0's pool would read back as 0. l32r only reaches
 * backwards, which is why the gates follow this region. */
    .align 4
    .global w1_message_at
w1_message_at:                  /* an odd value, so that the linker does */
#ifndef MSG_SRAM
    .word 0x50000000 - 1020     /* RTC slow memory, as the TRM's examples */
#else
    .word w1_data + W1_MESSAGE - 1020 /* not merge it with an equal literal */
#endif

    .align 256
    .global w1_end
w1_end:

/* ------------------------------------------------------------------ */
/* World0 gates. Each is a separate monitored entry address, and its
 * first instruction must be the _loop: World1 chooses LBEG, LEND and
 * LCOUNT, and a jump into a gate with PS.EXCM clear could loop back to an
 * address of World1's choice after the first instruction. The two bytes
 * before each label keep the assembler from padding the loop with a nop
 * at the label; build.sh checks the first instruction of every gate. The
 * gates stay in the same section as World1's region so that they come
 * after w1_message_at. */

.macro gate kind
    _loop a1, 9f                /* LBEG and LEND now point into this gate. */
    wsr.misc0 a2
    movi a2, 0
    wsr.icountlevel a2          /* World1 may have armed debug breaks on */
    wsr.ibreakenable a2         /* World0 code or data: drop them before */
    wsr.dbreakc0 a2             /* anything of World0's runs. The count */
    wsr.dbreakc1 a2             /* goes first: the rsil below may lower */
    isync                       /* the level from 6 and re-arm it. */
    rsil a2, 5                  /* World1 may have left interrupts open */
    wsr.misc2 a2                /* World1's PS, for the resume */
    wsr.misc1 a3
    movi a2, 0
    wsr.lcount a2
    l32r a3, w1_message_at      /* World1 memory: the data bus is still there. */
    s32i a2, a3, 1020
    movi a2, 1
    s32i a2, a3, 1020
    movi a2, 2
    s32i a2, a3, 1020
    movi a2, 3
    s32i a2, a3, 1020
#ifndef MSG_NO_READBACK
    l32i a2, a3, 1020
#endif
    memw
    movi a2, \kind
    j gate_common
9:
.endm

    .begin no-transform         /* no padding, no relaxation in the gates */
    .global w0_gate_user, w0_gate_kernel, w0_gate_double, w0_gate_nmi, w0_gate_debug
    .global w0_gate_level2, w0_gate_level3, w0_gate_level4, w0_gate_level5
    .align 4
    .skip 2
w0_gate_user:
    gate 1
    .align 4
    .skip 2
w0_gate_kernel:
    gate 2
    .align 4
    .skip 2
w0_gate_double:
    gate 3
    .align 4
    .skip 2
w0_gate_nmi:
    gate 4
    .align 4
    .skip 2
w0_gate_debug:
    gate 5
    .align 4
    .skip 2
w0_gate_level2:
    gate 6
    .align 4
    .skip 2
w0_gate_level3:
    gate 7
    .align 4
    .skip 2
w0_gate_level4:
    gate 8
    .align 4
    .skip 2
w0_gate_level5:
    gate 9

/* Step 8.7: World0 code a loop-back of World1's choosing would reach. If
 * the gate ever lands here, the run ends with KIND_HIJACK. */
/* Step 8.7 control: a monitored entry that does not start with _loop.
 * A loop-back armed after its first instruction reaches w0_hijack. */
    .align 4
    .skip 3                     /* puts the gate's loop where it needs no pad */
    .global w0_noloop
w0_noloop:
    or a2, a2, a2               /* 3 bytes, changes nothing */
    gate KIND_NOLOOP

    .align 4
    .skip 2
    .global w0_hijack
w0_hijack:
    gate KIND_HIJACK

/* World0's own vectors, active while the VECBASE override is on. Anything
 * but a window trap that arrives in World0 during a World1 session ends
 * the session: it may be an interrupt or debug break that World1 armed to
 * land inside a gate. Same prologue as the gates, so nothing of World1's
 * register state is trusted. */
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8
    .align 4
    .skip 2
w0_kill_\n:
    gate KIND_W0 + \n
    .endr
    .end no-transform

/* World0's vector table for World1 sessions (VECBASE override, World0
 * value). Window traps are handled here; everything else is a kill. */
    .section .text.w0vec,"ax"
    .align 1024
    .global w0_vectors
w0_vectors:
    window_vectors
    .org 0x180
    _j w0_kill_5
    .org 0x1c0
    _j w0_kill_6
    .org 0x200
    _j w0_kill_7
    .org 0x240
    _j w0_kill_8
    .org 0x280
    _j w0_kill_4
    .org 0x2c0
    _j w0_kill_3
    .org 0x300
    _j w0_kill_1
    .org 0x340
    _j w0_kill_0
    .org 0x3c0
    _j w0_kill_2
    .org 0x400

/* The rest of World0's gate code uses literals, which the assembler would
 * put at the start of the section holding the World1 vectors. */
    .section .text.w0gate,"ax"

    .align 4
    .global gate_common
gate_common:
    movi a3, w0_save
    s32i a2, a3, SAVE_KIND
    s32i a0, a3, 0
    s32i a1, a3, 4
    rsr.misc0 a2
    s32i a2, a3, 8
    rsr.misc1 a2
    s32i a2, a3, 12
    s32i a4, a3, 16
    s32i a5, a3, 20
    s32i a6, a3, 24
    s32i a7, a3, 28
    s32i a8, a3, 32
    s32i a9, a3, 36
    s32i a10, a3, 40
    s32i a11, a3, 44
    s32i a12, a3, 48
    s32i a13, a3, 52
    s32i a14, a3, 56
    s32i a15, a3, 60
    rsr.sar a2
    s32i a2, a3, SAVE_SAR
    rsr.epc1 a2
    s32i a2, a3, SAVE_EPC
    rsr.misc2 a2
    s32i a2, a3, SAVE_PS
    rsr.epc6 a2
    s32i a2, a3, SAVE_EPC6
    rsr.debugcause a2
    s32i a2, a3, SAVE_DCAUSE
    rsr.exccause a2
    s32i a2, a3, SAVE_CAUSE
    rsr.excvaddr a2
    s32i a2, a3, SAVE_VADDR
    rsr.windowbase a2
    s32i a2, a3, SAVE_WB
    rsr.windowstart a2
    s32i a2, a3, SAVE_WS
    rsr.ccount a2
    s32i a2, a3, SAVE_CCOUNT
    /* The other 12 quads, three at a time. MISC0 carries the pointer
     * across each rotation; the new a0..a3 belong to a quad already saved. */
    addi a2, a3, SAVE_HIGH
    wsr.misc0 a2
    .rept 4
    rotw 3
    rsr.misc0 a3
    s32i a4, a3, 0
    s32i a5, a3, 4
    s32i a6, a3, 8
    s32i a7, a3, 12
    s32i a8, a3, 16
    s32i a9, a3, 20
    s32i a10, a3, 24
    s32i a11, a3, 28
    s32i a12, a3, 32
    s32i a13, a3, 36
    s32i a14, a3, 40
    s32i a15, a3, 44
    addi a3, a3, 48
    wsr.misc0 a3
    .endr
    rotw 4                      /* 4 x 3 + 4 = 16 quads: back home. */
    /* Only this frame is live, on World0's own stack. */
    rsr.windowbase a2
    movi a3, 1
    ssl a2
    sll a3, a3
    wsr.windowstart a3
    rsync
#ifndef NO_ERI_RESET
    /* World1 can reach the debug registers over ERI, which no permission
     * covers: stop the performance counters and the trace, and clear the
     * debug control, before any World0 code runs on. */
    movi a2, 0
    movi a3, 0x101000           /* PGM */
    wer a2, a3
    movi a3, 0x100004           /* TRAXCTRL */
    wer a2, a3
    movi a2, -1
    movi a3, 0x102008           /* DCRCLR */
    wer a2, a3
    isync
#endif
    movi a1, w0_gate_stack + W0_GATE_STACK
    movi a2, PS_WOE | PS_UM | PS_INTLEVEL5
    wsr.ps a2
    rsync
    movi a8, gate_c
    movi a10, w0_save
    callx8 a8
    bnez a10, gate_exit

    /* Resume World1 at the saved EPC, which gate_c may have moved. */
    movi a2, PS_WOE | PS_UM | PS_EXCM | PS_INTLEVEL5
    wsr.ps a2
    rsync
    movi a3, w0_save
    l32i a2, a3, SAVE_EPC
    wsr.epc1 a2
    movi a4, w0_wcl             /* 0x600d0000, or RAM where QEMU has no WCL */
    l32i a4, a4, 0
    movi a5, 2
    s32i a5, a4, WCL_PREPARE
    s32i a2, a4, WCL_TRIGGER
    s32i a5, a4, WCL_UPDATE
    memw
    addi a2, a3, SAVE_HIGH + 192
    wsr.misc0 a2
    rotw 6
    rotw 6
    .rept 4
    rsr.misc0 a3
    addi a3, a3, -48
    wsr.misc0 a3
    l32i a4, a3, 0
    l32i a5, a3, 4
    l32i a6, a3, 8
    l32i a7, a3, 12
    l32i a8, a3, 16
    l32i a9, a3, 20
    l32i a10, a3, 24
    l32i a11, a3, 28
    l32i a12, a3, 32
    l32i a13, a3, 36
    l32i a14, a3, 40
    l32i a15, a3, 44
    rotw -3
    .endr
    movi a3, w0_save
    l32i a2, a3, SAVE_SAR
    wsr.sar a2
    l32i a2, a3, SAVE_WS
    wsr.windowstart a2
    l32i a4, a3, 16
    l32i a5, a3, 20
    l32i a6, a3, 24
    l32i a7, a3, 28
    l32i a8, a3, 32
    l32i a9, a3, 36
    l32i a10, a3, 40
    l32i a11, a3, 44
    l32i a12, a3, 48
    l32i a13, a3, 52
    l32i a14, a3, 56
    l32i a15, a3, 60
    l32i a2, a3, SAVE_PS        /* World1's own PS, with EXCM for the rfe */
    movi a0, PS_EXCM
    or a2, a2, a0
    wsr.ps a2
    rsync
    l32i a0, a3, 0
    l32i a1, a3, 4
    l32i a2, a3, 8
    l32i a3, a3, 12
    rsync
    rfe

    /* Back to the World0 code that called w1_launch, as if it returned.
     * Nothing of World1 is restored. */
gate_exit:
    movi a2, w0_wcl
    l32i a2, a2, 0
    s32i a2, a2, WCL_CANCEL
    memw
    movi a2, w0_launch_context
    l32i a0, a2, 0
    l32i a1, a2, 4
    rsr.windowbase a3
    movi a4, 1
    ssl a3
    sll a4, a4
    wsr.windowstart a4
    rsync
    movi a2, w0_save
    l32i a2, a2, SAVE_KIND
    retw

/* ------------------------------------------------------------------ */
/* int w1_launch(void *pc, void *sp, void *arg): enter World1 at pc with
 * a1 = sp and a2 = arg. Returns the gate kind that ended the run. */

    .section .text.w1_launch,"ax"
    .align 4
    .global w1_launch
    .type w1_launch, @function
w1_launch:
    entry a1, 48
    call12 w0_spill1            /* Only this frame stays in the register file. */
    movi a5, w0_launch_context
    s32i a0, a5, 0
    s32i a1, a5, 4
    movi a6, w0_wcl
    l32i a6, a6, 0
    movi a7, 2
    s32i a7, a6, WCL_PREPARE
    s32i a2, a6, WCL_TRIGGER
    s32i a7, a6, WCL_UPDATE
    memw
    wsr.epc1 a2
    movi a7, PS_WOE | PS_UM | PS_EXCM | PS_INTLEVEL5
    wsr.ps a7
    rsync
    mov a1, a3
    mov a2, a4
    movi a0, 0
    movi a3, 0
    movi a4, 0
    movi a5, 0
    movi a6, 0
    movi a7, 0
    movi a8, 0
    movi a9, 0
    movi a10, 0
    movi a11, 0
    movi a12, 0
    movi a13, 0
    movi a14, 0
    movi a15, 0
    rfe
    .size w1_launch, .-w1_launch

/* The same call12 chain as fiber_s3.S: touching a4, a8 and a12 of each
 * helper forces every older frame out of the register file. */
    .align 4
w0_spill1:
    entry a1, 48
    movi a4, 0
    movi a8, 0
    call12 w0_spill2
    retw
    .align 4
w0_spill2:
    entry a1, 48
    movi a4, 0
    movi a8, 0
    call12 w0_spill3
    retw
    .align 4
w0_spill3:
    entry a1, 48
    movi a4, 0
    movi a8, 0
    call12 w0_spill4
    retw
    .align 4
w0_spill4:
    entry a1, 48
    movi a4, 0
    movi a8, 0
    movi a12, 0
    retw
