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

typedef struct {
    uint32_t ring;        /* capacity of the ring now, 0 while none */
    uint32_t block;       /* bytes of the lease: the ring and the state */
    uint32_t bytes;       /* MP3 bytes put into the ring, since start */
    uint32_t connections; /* sources opened, since start */
    uint32_t peak;        /* deepest stack any stream fiber used, bytes */
    bool running;         /* a stream fiber is alive */
} svc_play_stats_t;

svc_play_stats_t svc_play_stats(void);
