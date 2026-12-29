/* The service room: every byte the service fibers need beyond the
 * network. It has two parts. See "Room on the Cardputer" in README.md
 * for the sizes and the reasons.
 *
 * The static part is always there: the connections (svc_conn_t, mostly
 * the TLS record buffer) and SVC_ROOM_STACKS fiber stacks, so a service
 * can run with no app open (the Store, the update).
 *
 * The borrowed part is memory that its owner lends while it does not
 * need it. On the Cardputer that is the app page above the open app's
 * own memory: app_host.c lends it when an app opens and recalls it
 * before anything else takes the page. Service buffers and the stacks
 * of the tasks past SVC_ROOM_STACKS are leases on it. A lease belongs to
 * the fiber that took it until it is returned or the fiber ends. A
 * recall cancels every holder and steps it until it lets go.
 *
 * There are fewer connections than tasks. A fiber that finds every
 * connection taken waits for one in a first-come line, for at most
 * SVC_ROOM_WAIT ms, and then gets NULL, which the seam reports as no
 * room (DOWNLOAD_NO_MEMORY, a NULL stream). A fiber that already holds
 * a connection never waits for another, so it cannot wait on itself.
 *
 * Only the scheduler's turn, the app host between turns and the fibers
 * they step call in here, one at a time. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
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
/* Task stacks in the static part. The other tasks borrow theirs. */
#ifndef SVC_ROOM_STACKS
#define SVC_ROOM_STACKS 1
#endif
/* Leases out at once. */
#ifndef SVC_ROOM_LEASES
#define SVC_ROOM_LEASES 8
#endif
/* Steps a recall gives a cancelled holder to let go. */
#ifndef SVC_ROOM_RECALL_STEPS
#define SVC_ROOM_RECALL_STEPS 8
#endif
_Static_assert(SVC_ROOM_STACKS <= SVC_TASKS, "more static stacks than tasks");

/* The static stack of task slot index, SVC_TASK_STACK bytes, 16-byte
 * aligned. NULL past SVC_ROOM_STACKS. */
uint8_t *svc_room_stack(unsigned index);

/* Lend size bytes at base to the room until svc_room_recall returns
 * true. Ignored while something is lent or a recall is pending. */
void svc_room_lend(void *base, size_t size);
/* Ask for the lent memory back. New leases are refused from now on.
 * Every fiber holding a lease is cancelled and stepped, at most
 * SVC_ROOM_RECALL_STEPS times. True once nothing is lent out, and also
 * when nothing was lent: the memory is then its owner's again. False
 * while a holder still runs; ask again later. Never from a fiber. */
bool svc_room_recall(void);
/* On a fiber: size bytes, 16-byte aligned, from the lent memory. NULL
 * outside a fiber, with nothing lent, during a recall or when no piece
 * is large enough. A service then reports offline or busy. */
void *svc_room_borrow(size_t size);
/* The same for a given fiber, which need not run yet: task stacks. */
void *svc_room_lease(const s3_fiber_t *holder, size_t size);
/* Off a fiber only: size bytes for the scheduler side's own synchronous
 * use, such as reading the chat settings for the open app. It has no
 * holder, so it must go back with svc_room_return before the caller
 * returns, or, for s3_app_spare (app.h), before the end of the open app asks
 * for the page. NULL on a fiber and in the cases above. */
void *svc_room_scratch(size_t size);
void svc_room_return(void *lease);
/* The fiber ended or broke: its connections and leases go back now, so
 * a task slot can start again at once. tasks.c calls this. */
void svc_room_forget(const s3_fiber_t *fiber);

typedef struct {
    unsigned used;      /* connections taken now */
    unsigned waiting;   /* fibers in the line now */
    unsigned waited;    /* takes that had to wait, since start */
    unsigned refused;   /* takes that ended without a connection, since start */
    unsigned reclaimed; /* connections taken back from broken or ended fibers */
    unsigned leases;    /* leases out now */
    size_t lent;        /* bytes lent to the room now, 0 when none */
    size_t borrowed;    /* bytes of it in leases now */
} svc_room_stats_t;

svc_room_stats_t svc_room_stats(void);
