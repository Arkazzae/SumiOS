#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "shell/link.h"

/* The memory card lent to a computer as a USB drive, and taken back. The
 * card has one owner at a time: from blocks_lend(true) to blocks_lend(false)
 * only drive.c touches it. See "The card as a drive" in usb/README.md. */
const link_drive_t *s3_drive(void); /* Only reads. `available` and `music` are home.c's. */
void s3_drive_give(void);
void s3_drive_take(void);
void s3_drive_close(void); /* BACK or FAILED has been read. */
bool s3_drive_pending(void);
/* One pass. True when the screen should change: at most twice a second for
 * what the computer writes, as a picture holds up the USB port. */
bool s3_drive_step(uint32_t now);
unsigned s3_drive_wait(void); /* ms until the next pass */
