/* A FAT16 card in RAM behind the card's block calls (card/blocks.h), for
 * the service tests on the host and in QEMU. No SPI, no SD model.
 *
 * FAT16 needs at least 4,085 clusters, so the volume has 4,100 clusters of
 * one sector, but only the first RAM_CLUSTERS are stored. The FAT marks
 * every other cluster bad, so the volume really is full once those are
 * used: a write past them fails with OS_FULL, not with an I/O error. Only
 * the first sector of each FAT copy is stored. The others read as bad
 * marks and refuse writes, which the allocator never attempts. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { RAM_CLUSTERS = 80, RAM_FAT = 17, RAM_ROOT = 2 };

typedef struct {
    uint8_t boot[512], fat[2][512], root[RAM_ROOT][512];
    uint8_t data[RAM_CLUSTERS][512];
    bool removed; /* every block call fails, as with the card pulled out */
} ram_card_t;

extern ram_card_t ram_card;

/* An empty volume, inserted. */
void ram_card_format(void);
