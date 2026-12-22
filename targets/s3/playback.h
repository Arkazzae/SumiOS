#pragma once

#include <stddef.h>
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
/* While refused, no list and no scan starts, a paused or finished list
 * does not go on (s3_play_pause(false)) and no other track is chosen
 * (s3_play_move). What plays is not stopped. */
void s3_play_refuse(bool refuse);
/* True while a source is open: the decoder and its buffers are in use
 * then and only then. */
bool s3_play_open(void);

/* Bytes of MP3 from the network for the tracks of a list that are
 * addresses (svc/play.c). Without one, os_play refuses addresses. All
 * calls come from the scheduler's turn or a fiber it steps, one at a
 * time, never from an interrupt. */
typedef struct {
    /* Connect to source, or to the address the last PLAYER_MOVED named
     * when source is NULL. The ring is empty from now on. False when there
     * is no task to run it. The source stays readable until close. */
    bool (*open)(const char *source, bool compact);
    void (*close)(void);
    /* Nothing is open or starting: give the memory back. */
    void (*quit)(void);
    /* The next player_event_t about the source, PLAYER_TICK for none. */
    int (*event)(void);
    size_t (*read)(void *to, size_t size);
    size_t (*waiting)(void);
    /* The server is done: nothing comes after the bytes waiting now. */
    bool (*ended)(void);
    /* Copies what the stream says it plays when that changed. */
    bool (*says)(char *out, size_t size);
} s3_live_t;
void s3_play_live(const s3_live_t *source);
/* os_play for an owner that is not the open app, such as Nami's paired
 * browser ("nami"). */
bool s3_play_list(const os_track_t *tracks, int count, int first, bool compact, const char *owner);

/* The system's /music browser. Its list stays alive after leaving System. */
void s3_play_scan(void);
bool s3_play_scanning(void);
void s3_play_cancel_scan(void);
