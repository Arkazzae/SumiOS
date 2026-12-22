/* A software model of the Bluetooth LE core behind ble/radio.h, for host
 * tests. The test plays the air: it starts the programmed event, hands
 * over packets as they are on the air and takes the answers. CRC,
 * whitening, SN and NESN, MD, flow control and AES-CCM are here because
 * the hardware is expected to do them.
 *
 * Built with S3_BLE_TX, the same functions drive ble/peripheral.c and the
 * model of the core's registers in ble_registers.c instead. */
#pragma once
#include "../ble/ll.h"

enum { CORE_PACKET = 4 + 2 + 255 + 3 }; /* Access address, header, payload, CRC. */

typedef struct {
    uint32_t time;     /* Preamble start, on the model's clock. */
    uint8_t channel;
    uint16_t size;
    uint8_t bytes[CORE_PACKET]; /* From the access address on, whitened. */
} core_packet_t;

typedef struct {
    ble_ll_t *ll;
    uint32_t clock;
    const ble_radio_event_t *event; /* Programmed, NULL if none. */
    bool running, over;             /* Begun; closed for more packets. */
    uint8_t bad;                    /* CRC errors in a row. */
    ble_radio_result_t result;
    unsigned locked, notified, cancelled;
    uint32_t earliest; /* When the next packet may start. */
} core_t;

void core_init(core_t *core, ble_ll_t *ll, ble_radio_t *radio, uint16_t ppm, uint16_t lead);
/* Whitens and unwhitens (Vol 6 Part B 3.2). */
void core_whiten(uint8_t channel, uint8_t *data, unsigned size);
/* CRC (3.1.1) as its three octets on the air. */
void core_crc(uint32_t init, const uint8_t *data, unsigned size, uint8_t crc[3]);
void core_frame(core_packet_t *out, uint32_t access, uint32_t crc_init, uint8_t channel,
                const uint8_t *pdu, unsigned size);
/* Time passes, on the model's clock. Never back. */
void core_goto(core_t *core, uint32_t time);
/* Begins the programmed event at its start time. True with the ADV_IND in
 * `out` for advertising, false for a connection event, which listens. */
bool core_begin(core_t *core, core_packet_t *out);
/* A packet arrives. True with the answer in `out`. */
bool core_receive(core_t *core, const core_packet_t *in, core_packet_t *out);
/* Ends the event and calls ble_ll_done(). */
void core_end(core_t *core);
/* The event cannot run. */
void core_miss(core_t *core);
