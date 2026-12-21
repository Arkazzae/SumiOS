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
#define SAVE_WORDS      76

/* w1_data: the box, then the message word, then the stack. */
#define W1_MESSAGE      64
#define W1_STACK        2048
#define W1_SIZE         (256 + W1_STACK)

#define W0_GATE_STACK   4096
