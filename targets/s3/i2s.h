#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { S3_FRAMES = 256, S3_BUFFERS = 10 };

/* Single producer. Return 1 with a retired DMA block, 0 when full,
 * or -1 on a stalled or invalid DMA link. Publish a claimed block once. */
bool s3_tx_start(void);
int s3_tx_take(int16_t **samples);
/* `notes` says that nothing but notes.c is in the block, or silence. Only such a block may be
 * written again, and only while every block after it is one too. */
void s3_tx_publish(bool notes);
/* None of the blocks published so far may be written again. */
void s3_tx_keep(void);
void s3_tx_stop(void);

/* The queue from its end: 1 is the block published last, 0 the claimed or next one. The slot is the
 * block's place in the ring, 0 to S3_BUFFERS - 1. */
unsigned s3_tx_slot(unsigned back);
/* How many blocks from the end may still be written again. The one in transfer and the one after it
 * never may. */
unsigned s3_tx_again(void);
/* Looks once more where the DMA is, then replaces the samples. False leaves the block as it is. */
bool s3_tx_rewrite(unsigned back, const int16_t *samples);

/* The microphone uses the same pins, DMA memory and codec. RX and TX
 * exclude each other. Release each completed input block once. */
bool s3_rx_start(void);
int s3_rx_take(const int16_t **samples);
void s3_rx_release(void);
/* After -1: the DMA only came round to a block that was not released in
 * time. A stop and a start put that right. */
bool s3_rx_overrun(void);
void s3_rx_stop(void);
