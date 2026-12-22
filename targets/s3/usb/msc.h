#pragma once
#include <stdbool.h>
#include <stdint.h>

/* One removable disk of 512-byte blocks for the computer on the USB port. */
enum { MSC_BLOCK = 512, MSC_REPLY = 64, MSC_SERIAL = 32 };
/* The first three are those of sd_read() and sd_write(). ERROR fails this
 * block only and the disk stays. After GONE there is no disk any more. */
enum msc_result { MSC_GONE = -2, MSC_ERROR, MSC_WAIT, MSC_READY };

/* Both calls take one step and never wait. The same request comes again after
 * MSC_WAIT until it ends, also after a bus reset and after msc_finish(). A
 * block to write does not change meanwhile. MSC_READY from write means that
 * the card has the block. */
typedef struct {
    void *context;
    enum msc_result (*read)(void *context, uint32_t lba, uint8_t block[MSC_BLOCK]);
    enum msc_result (*write)(void *context, uint32_t lba, const uint8_t block[MSC_BLOCK]);
    uint64_t sectors;   /* 1 to 2^32 */
    const char *serial; /* 12 to 32 characters from 0-9A-F, copied */
    uint8_t *buffer;    /* blocks * MSC_BLOCK bytes, the caller's until msc_close() */
    unsigned blocks;    /* at least 1, see README.md for more */
} msc_disk_t;

typedef struct {
    uint32_t commands;      /* taken since msc_open() */
    uint32_t read, written; /* blocks sent to the computer, blocks the card has */
    uint32_t since;         /* the suspend, in the time of msc_step() */
    bool configured, reading, writing, prevented, suspended;
    bool ejected;           /* and the computer has its answer */
    bool gone;              /* the card */
    bool open;              /* a WRITE without its answer, until the next command */
} msc_view_t;

typedef struct {
    msc_disk_t disk;
    msc_view_t view;
    char serial[MSC_SERIAL + 1];
    uint8_t reply[MSC_REPLY], phase, status, sense[3];
    uint32_t now, tag, expected, limit, at, first, blocks, done, card, slot, sense_lba;
    bool addressed, in, ended, ejecting, sense_valid, stalled[2];
    bool busy, writes, orphan, finishing, broken;
} msc_t;

/* The caller owns the memory until msc_close(). As with ncm_open(), attach
 * with otg_connect() only after the serial port has had time to detach. */
bool msc_open(msc_t *memory, const msc_disk_t *disk);
/* One pass: at most one packet each way and one step of the card. False once
 * the controller has failed. Go on until msc_rested() also then. */
bool msc_step(uint32_t now);
msc_view_t msc_view(void);
/* Take no more commands and send no more answers. The block in hand still
 * ends in msc_step(), then the disk is at rest and can be closed. */
void msc_finish(void);
bool msc_rested(void);
/* Detaches. False while a block is in hand: the disk then stays open. */
bool msc_close(void);
