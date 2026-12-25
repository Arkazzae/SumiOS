#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { NCM_NTB = 2048, NCM_FRAMES = 8, NCM_FRAME = 1514 };
typedef struct {
    uint8_t rx[NCM_NTB], tx[NCM_NTB], mac[6];
    uint16_t start[NCM_FRAMES], size[NCM_FRAMES], sequence;
    unsigned filled, next, count, queued, sent, notify, expected;
    uint32_t packets;
    bool addressed, configured, active, asleep, zlp;
} ncm_t;

/* The caller owns the buffers until ncm_close. Attach only after the
 * serial port has had time to detach. */
bool ncm_open(ncm_t *memory, const uint8_t host[6]);
void ncm_close(void);
bool ncm_step(void);
bool ncm_online(void);
/* Configured and not asleep: the host still owns the interface, even while
 * the data altsetting 0 is selected during its initialization. */
bool ncm_attached(void);
/* Bulk packets in and out so far. Each step moves at most one of each. */
uint32_t ncm_packets(void);
unsigned ncm_receive(const uint8_t **frame);
uint8_t *ncm_transmit(void);
bool ncm_submit(unsigned size);
