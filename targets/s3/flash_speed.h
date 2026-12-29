/* The speed and mode of the flash as the caches read it. The loader's header
 * asks for DIO at 40 MHz, the slowest there is. The system goes faster by
 * itself at each start, once a check has read the same data at both speeds.
 * Why it is not in the loader's header, and the rest: flash_speed.md. */
#pragma once
#include <stdint.h>

/* What a build may ask for, S3_FLASH_SPEED. The two below the last are there
 * to compare the three on a device. */
enum {
    S3_FLASH_AS_FOUND,          /* DIO, 40 MHz: the loader's header */
    S3_FLASH_DIO_80,
    S3_FLASH_QIO_80,            /* only where the chip already has quad lines on */
};

enum {
    S3_SPEED_KEPT,              /* the check passed, or nothing was asked for */
    S3_SPEED_CLOCK,             /* the CPU does not run from the PLL */
    S3_SPEED_PADS,              /* flash on other pads, or with eight lines */
    S3_SPEED_FOUND,             /* the ROM left other settings than ours */
    S3_SPEED_HELD,              /* a register did not take its value */
    S3_SPEED_DIFFERS,           /* the check read something else */
    S3_SPEED_NOT_READ,          /* the check did not reach the flash */
    S3_SPEED_NOT_MOVED,         /* the switch could not be copied to RAM */
    S3_SPEED_UNSURE,            /* two reads differ even as found: nothing was tried */
};

typedef struct {
    uint8_t wanted, setting;    /* S3_FLASH_ */
    uint8_t why;                /* S3_SPEED_, of the last setting that was tried */
    uint8_t quad;               /* S3_SPEED_ that ended four lines, if two came after */
    uint8_t status;             /* the chip's status register 2 */
    uint32_t id;                /* maker, type, capacity */
    uint32_t slow, fast;        /* CPU cycles for a line, as found and at the end */
    uint32_t cycles;            /* all of it */
} s3_flash_speed_t;

/* Once, after the CPU clock and before CPU1, an interrupt or a second user of
 * the caches. mhz is what the CPU runs at. The caller keeps the answer, zeroed
 * before, where it has room. */
void s3_flash_speed_start(s3_flash_speed_t *s, unsigned mhz);

/* Three words each for the lines that a start sends: what was decided and the
 * registers as they are now, then the chip and the times. */
void s3_flash_speed_report(const s3_flash_speed_t *s, uint32_t mode[3], uint32_t chip[3]);
