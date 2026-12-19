#include "uart.h"

/* Standalone fallback. Never attempt repair or writes to the virtual disk. */
static _Alignas(16) volatile unsigned scratch[16];

void probe(void)
{
    emit("@recovery-check\n");
    for (unsigned i = 0; i < 16; ++i) {
        if (scratch[i]) {
            emit("!recovery-bss\n");
            return;
        }
        scratch[i] = 0x55aa55aa ^ i;
    }
    for (unsigned i = 0; i < 16; ++i) {
        if (scratch[i] != (0x55aa55aa ^ i)) {
            emit("!recovery-ram\n");
            return;
        }
    }
    emit("@recovery\n");
}
