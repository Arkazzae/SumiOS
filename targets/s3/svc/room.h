/* The service room: every byte the service fibers need beyond the
 * network, in one place and all static. Connections (svc_conn_t, mostly
 * the TLS record buffer) and fiber stacks live here. See "Room on the
 * Cardputer" in README.md for the sizes and why they are not borrowed.
 *
 * There are fewer connections than tasks. A fiber that finds every
 * connection taken waits for one in a first-come queue, for at most
 * SVC_ROOM_WAIT ms, and then gets NULL, which the seam reports as no
 * room (DOWNLOAD_NO_MEMORY, a NULL stream). A fiber that already holds
 * a connection never waits for another, so it cannot wait on itself. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "svc.h"
#include "tasks.h"
#include "../fiber.h"

#ifndef SVC_ROOM_WAIT
#define SVC_ROOM_WAIT 10000 /* ms a fiber waits for a connection */
#endif
/* Fibers that may wait for a connection at once. */
#ifndef SVC_ROOM_QUEUE
#define SVC_ROOM_QUEUE (SVC_TASKS + 2)
#endif

/* The stack of task slot index, SVC_TASK_STACK bytes, 16-byte aligned. */
uint8_t *svc_room_stack(unsigned index);

typedef struct {
    unsigned used;    /* connections taken now */
    unsigned waiting; /* fibers in the queue now */
    unsigned waited;  /* takes that had to queue, since start */
    unsigned refused; /* takes that ended without a connection, since start */
    unsigned reclaimed; /* connections taken back from broken or ended fibers */
} svc_room_stats_t;

svc_room_stats_t svc_room_stats(void);
