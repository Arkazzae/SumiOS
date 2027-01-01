#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { SD_BYTES = 512 };
enum sd_result { SD_ERROR = -1, SD_WAIT, SD_READY };
typedef struct {
    uint32_t since, sector;
    uint64_t sectors;
    unsigned phase;
    bool block;
    uint8_t sent; /* blocks of a run */
} sd_t;

/* Each step yields between commands and while waiting for a data token.
 * The caller supplies wrapping milliseconds and repeats the same request
 * on SD_WAIT. Output is valid only on SD_READY. Stop releases the bus.
 *
 * Each step asks the card before it counts the time, so a caller held up
 * past a limit still takes an answer that came meanwhile. */
void sd_start(sd_t *card, uint32_t now);
enum sd_result sd_init(sd_t *card, uint32_t now);
/* The card's CID register, which no two cards share. After sd_init. */
enum sd_result sd_identity(sd_t *card, uint32_t now, uint8_t cid[16]);
enum sd_result sd_read(sd_t *card, uint32_t now, uint32_t lba, uint8_t out[SD_BYTES]);
enum sd_result sd_write(sd_t *card, uint32_t now, uint32_t lba, const uint8_t in[SD_BYTES]);
/* `count` blocks that follow each other, 1 to SD_RUN, with one command. The card
 * programs them together, which takes a fraction of the time of one by one. Each
 * step sends one block. SD_RUN of them at 250 ms, the longest that a good card
 * takes for one, still end before the watchdog does (guard.h). */
enum { SD_RUN = 32 };
enum sd_result sd_write_run(sd_t *card, uint32_t now, uint32_t lba, const uint8_t *in, unsigned count);
void sd_stop(sd_t *card);
