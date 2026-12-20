#pragma once
#include "../flash.h"

/* In-memory NOR for both the host suite and the USB RAM probe. */
typedef struct {
    unsigned reads, programs, erases, fail_read, fail_change, partial;
    bool misprogram, invalid;
} nor_io_t;
extern nor_io_t nor;
extern uint8_t disk[S3_VOLUME];
void reset_io(void);
