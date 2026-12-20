#pragma once

#include "shell/live.h"

/* One producer on the scheduler thread. DMA consumes only complete
 * blocks, never reads SD or invokes a decoder. */
extern const live_play_t *const s3_play;
void s3_play_time(int64_t now);
bool s3_play_pending(void);
int s3_play_step(void);
bool s3_play_output(int16_t *samples);
bool s3_play_ready(void);
bool s3_play_changed(void);
void s3_play_pause(bool pause);
void s3_play_move(int by);
void s3_play_seek(uint32_t seconds);
void s3_play_stop(void);
void s3_play_forget(void);

/* The system's /music browser. Its list stays alive after leaving System. */
void s3_play_scan(void);
bool s3_play_scanning(void);
void s3_play_cancel_scan(void);
