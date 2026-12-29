/* CPU1, the second core. It stands in its reset and has two users, never at the
 * same time: Espressif's closed radio driver (vendor/port_s3.c) and the pictures
 * of a large app (send.c). All calls are CPU0's. */
#pragma once

/* What idle.S keeps of a fault on CPU1 while it sends pictures, at this offset
 * of ram_core1. The driver has vectors and a record of its own. */
#define S3_CORE1_FAULT 16

#ifndef __ASSEMBLER__
#include <stdbool.h>
#include <stdint.h>

enum { S3_CORE1_ANY, S3_CORE1_RADIO, S3_CORE1_PICTURES };

/* Only CPU0 changes the owner. Check before touching memory and cache
 * registers that the other user may still need. */
bool s3_core1_free(void);
/* Lets it run from `entry`, where its ROM calls with a stack of the ROM's:
 * 0x3fceb710 to 0x3fced710 is written until `entry` has changed it. False while
 * the other user has it. */
bool s3_core1_start(unsigned who, void (*entry)(void));
/* Into the reset, wherever it is. Nothing if the other user has it. S3_CORE1_ANY
 * stops it for both, on the way to a restart. Lies in the window of the resident
 * code, as a fault may come before SRAM0 is there. */
void s3_core1_stop(unsigned who);

/* send.c's state. It stands here because of where core1.c is linked (sources.sh). */
extern uint8_t s3_core1_pictures;
#endif
