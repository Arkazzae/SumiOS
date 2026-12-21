/* The release's stream player (components/system/src/play.c) on a
 * service fiber: the network source behind the native player's
 * addresses (s3_live_t in ../playback.h). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Hands the source to the player. Until then the player refuses
 * addresses, and an image that never calls this links no stream. */
void svc_play_start(void);
/* The open app is closing and its page goes back: a stream that plays
 * from it stops now, as the room is about to recall its lease. A list of
 * files on the card plays on. app_host.c calls this. */
void play_end_app(void);

/* Free bytes a station's ring leaves on the lent page when a smaller
 * ring would, for its album picture (album_fetch.c): the album task's
 * stack, its request, a picture of up to 16 KiB and the pixels. */
#define SVC_PLAY_SPARE 40960

/* The album picture's pixels, a lease held for the stream fiber: it
 * stays while the stream runs and goes with it. One at a time, a new one
 * replaces the last. NULL without a stream or room. */
void *svc_play_hold(size_t size);
/* The held lease, NULL once the stream has stopped. */
void *svc_play_held(void);
void svc_play_drop(void);
/* The stream fiber's clock, the time of its last step, for callers
 * outside a fiber. 0 without a stream. */
uint32_t svc_play_now(void);

typedef struct {
    uint32_t ring;        /* capacity of the ring now, 0 while none */
    uint32_t block;       /* bytes of the lease: the ring and the state */
    uint32_t bytes;       /* MP3 bytes put into the ring, since start */
    uint32_t connections; /* sources opened, since start */
    uint32_t peak;        /* deepest stack any stream fiber used, bytes */
    bool running;         /* a stream fiber is alive */
} svc_play_stats_t;

svc_play_stats_t svc_play_stats(void);
