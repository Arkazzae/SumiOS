/* A computer and a card for the USB drive's tests. The computer keeps the
 * data toggles and follows the Bulk-Only Transport. The card is RAM that
 * answers in steps and checks on its own what it is asked to do. */
#pragma once
#include "../usb/msc.h"
#include "usb_model.h"

#ifndef MSC_DISK_BLOCKS
#define MSC_DISK_BLOCKS 256
#endif
enum { DISK_BLOCKS = MSC_DISK_BLOCKS, HOST_GUARD = 64, HOST_SLOTS = 16 };

typedef struct {
    uint8_t bytes[DISK_BLOCKS][MSC_BLOCK];
    uint64_t sectors;
    uint32_t base;     /* the address of the first stored block */
    unsigned delay;    /* steps that say MSC_WAIT before each answer */
    unsigned steps, begun, written;
    unsigned error_at, gone_at; /* counted in steps, 0 for never */
    bool busy, writes, gone;
    uint32_t lba;
    unsigned left;
    uint8_t *block, copy[MSC_BLOCK];
} disk_t;
extern disk_t disk;

enum { HOST_ENDED, HOST_CUT, HOST_STALLED };
typedef struct {
    int end;
    unsigned status;
    uint32_t residue, moved;
    bool stalled; /* the data were ended by a stall */
} answer_t;

typedef struct {
    usb_wire_t wire;
    uint32_t now, tag;
    unsigned passes, packets;
    /* Called once after that many half passes, before or after msc_step().
     * True when the computer gives up what it was doing. */
    unsigned cut_at;
    bool (*cut)(void);
    /* The WRITE on its way, and how much of it the device has taken. */
    uint32_t first, count, sent;
    const uint8_t *data;
} host_t;
extern host_t host;

/* For a drive that is not opened here: one pass of it, false when the
 * computer has lost it, and what its card holds. NULL for the disk above. */
extern bool (*host_step)(uint32_t now);
extern bool (*host_card)(uint32_t lba, uint8_t block[MSC_BLOCK]);

void disk_fill(uint64_t sectors, uint32_t base, unsigned delay);
void host_open(unsigned slots);
void host_close(void);
void host_guards(void);
bool host_pass(void);
int host_control(unsigned type, unsigned code, unsigned value, unsigned index, unsigned size,
                 uint8_t *out);
void host_configure(void);
void host_clear(bool in);
void host_recover(void);
int host_out(const uint8_t *bytes, unsigned size);
int host_in(uint8_t packet[64]);
/* One command with its wrappers. The data buffer holds length bytes. */
answer_t host_command(const uint8_t *cdb, unsigned size, bool in, uint32_t length, void *data);
/* READ(10) and WRITE(10) as they should be. */
answer_t host_blocks(bool write, uint32_t lba, unsigned count, void *data);
