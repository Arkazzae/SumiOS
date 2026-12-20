#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { S3_FRAMES = 256, S3_BUFFERS = 10 };

/* Single producer. Return 1 with a retired DMA block, 0 when full,
 * or -1 on a stalled or invalid DMA link. Publish a claimed block once. */
bool s3_tx_start(void);
int s3_tx_take(int16_t **samples);
void s3_tx_publish(void);
void s3_tx_stop(void);

/* The microphone uses the same pins, DMA memory and codec. RX and TX
 * exclude each other. Release each completed input block once. */
bool s3_rx_start(void);
int s3_rx_take(const int16_t **samples);
void s3_rx_release(void);
void s3_rx_stop(void);
