/* Shared by world.S and probe.c. */
#pragma once

#define WCL_BASE        0x600d0000
#define WCL_TRIGGER     0x140
#define WCL_PREPARE     0x144
#define WCL_UPDATE      0x148
#define WCL_CANCEL      0x14c

#define PS_INTLEVEL5    5
#define PS_EXCM         0x10
#define PS_UM           0x20
#define PS_WOE          0x40000

/* w0_save, in bytes. */
#define SAVE_SAR        64
#define SAVE_EPC        68
#define SAVE_PS         72
#define SAVE_CAUSE      76
#define SAVE_VADDR      80
#define SAVE_WB         84
#define SAVE_WS         88
#define SAVE_CCOUNT     92
#define SAVE_HIGH       96 /* The other 48 registers, raw. */
#define SAVE_KIND       288
#define SAVE_EPC6       292 /* debug exceptions return through EPC6 */
#define SAVE_DCAUSE     296
#define SAVE_WORDS      76

/* w1_data: the box, then the message word, then the stack. */
#define W1_MESSAGE      64
#define W1_STACK        2048
#define W1_SIZE         (256 + W1_STACK)

#define W0_GATE_STACK   4096

/* Attack tests (steps 8.6, 8.7, 8.12, 8.13): fields after the box. */
#define T_MSG           128 /* the WCL message address */
#define T_GATE          132 /* w0_gate_user */
#define T_HIJACK        136 /* World0 code a loop-back would reach */
#define T_RESUME        140 /* the jx of w1_irq, as a forged EPC1 */
#define T_K             144
#define T_READ          148
#define T_ITER          152
#define T_IBREAK        156
#define T_DBREAK        160
#define T_DBREAKC       164
#define T_ICOUNTLEVEL   168
#define T_START         172
#define T_SCRIPT        192 /* {op, address, value} x 12, op 0 ends */
#define T_SCRIPT_MAX    12
#define KIND_NOLOOP     13
#define T_TIMER         48  /* the box's timer flag, set by the gate */

/* Kinds below 10 are the gates; World0's own vectors use 20 + n. */
#define KIND_HIJACK     12
#define KIND_W0         20
