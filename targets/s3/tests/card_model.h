#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool standard, disconnected, idle, damaged, bad_echo, bad_voltage, bad_csd, busy, bad_token;
    bool zero_csd_crc, zero_cid_crc;
    unsigned fail_at, transfers, reads, length, activate, idle_bytes;
    bool started, selected, fast, fault;
    bool reject_write, program_busy, bad_status;
    unsigned runs; /* of blocks with one command, that came to their end */
    unsigned writes, fail_write, last_write; /* The power went with last_write: nothing after it is written. */
    bool (*program)(uint32_t lba, const uint8_t bytes[512]);
    uint32_t last;
    void (*busy_byte)(void); /* Called for each status byte while program_busy. */
    unsigned bytes; /* on the bus */
    unsigned serial, slow; /* in the CID; status bytes until a write is done */
    bool bad_cid, no_cid;
    unsigned token_early; /* Reduce the usual delay of 18 bytes. */
    bool powered; /* a card just put in: it answers nothing before CMD0 */
} card_model_t;
extern card_model_t model;
bool card_model_busy(void); /* A block is being programmed. */
void card_model_insert(unsigned serial); /* in place of the one that was there */
bool model_sector(uint32_t lba, uint8_t out[512]);
