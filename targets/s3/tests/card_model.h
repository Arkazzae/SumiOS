#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool standard, disconnected, idle, damaged, bad_echo, bad_voltage, bad_csd, busy, bad_token;
    unsigned fail_at, transfers, reads, length, activate, idle_bytes;
    bool started, selected, fast, fault;
    bool reject_write, program_busy, bad_status;
    unsigned writes, fail_write;
    bool (*program)(uint32_t lba, const uint8_t bytes[512]);
    uint32_t last;
    unsigned bytes; /* on the bus */
} card_model_t;
extern card_model_t model;
bool model_sector(uint32_t lba, uint8_t out[512]);
