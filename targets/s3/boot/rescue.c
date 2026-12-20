#include "uart.h"

#include <stdbool.h>

/* Run before using the built-in desktop. The rescue build has no flash driver. */
static _Alignas(16) volatile unsigned scratch[16];

bool s3_recovery_check(void)
{
    emit("@recovery-check\n");
    for (unsigned i = 0; i < 16; ++i) {
        if (scratch[i]) {
            emit("!recovery-bss\n");
            return false;
        }
        scratch[i] = 0x55aa55aa ^ i;
    }
    for (unsigned i = 0; i < 16; ++i) {
        if (scratch[i] != (0x55aa55aa ^ i)) {
            emit("!recovery-ram\n");
            return false;
        }
    }
    emit("@recovery\n");
    return true;
}
