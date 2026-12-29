/* One large block of memory for an app that asks for more than its page can
 * give: `arena` of the RAM plan (tools/ram/buffers.json, mode `game`). It lies
 * over the memory of the music player, the service tasks, Wi-Fi and the
 * app page. So those are stopped first, and it is handed out only when each
 * of them says that it is done. None of them knows about the arena.
 *
 * The launch takes it before the app opens and gives it back after the app
 * has closed. All calls are for the scheduler's stack. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { S3_ARENA_STATE = 8192 }; /* the most an app may have for its state */
enum { S3_ARENA_WAIT_MS = 1000 };
typedef enum { S3_ARENA_WAIT, S3_ARENA_READY, S3_ARENA_REFUSED } s3_arena_t;

/* One step, once a scheduler turn, with the same `state` until the answer is
 * not S3_ARENA_WAIT. The app must open in the turn that answers READY.
 * REFUSED S3_ARENA_WAIT_MS after the second call, for a larger state, or when
 * it is taken already: everything is as before, except that music has stopped.
 * The time of the first call does not count. It may be from before the app was
 * copied from the card, which takes longer than that. */
s3_arena_t s3_arena_take(uint32_t now, size_t state);
/* Zeroes it and lets the others start again. Wi-Fi and the tunnel come back
 * by themselves. Nothing without a take. */
void s3_arena_give(void);

/* The block without the state, and its size. NULL and 0 unless taken. */
void *s3_arena(size_t *size);
/* The app's state, at the upper end, aligned to 16. NULL unless taken. */
void *s3_arena_state(void);
