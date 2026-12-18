/* Running one installed app: its pages mapped at OS_APP_CODE, its memory and its task.
 *
 * The app's functions run in a task of their own on core 1, below the screen task. The screen task
 * asks for one call at a time, comes back at once and looks at run_done() whenever it wakes up:
 * the app's task wakes it with keyboard_wake() when a call has returned. */
#pragma once

#include "gfx/stream.h"
#include "package.h"
#include "sumios.h"

/* The oldest app interface the system still runs. The newest is SUMIOS_API. */
enum { RUN_API_MIN = 1 };

typedef enum {
    RUN_OPENED,
    RUN_TOO_NEW,   /* It needs a newer system. */
    RUN_TOO_OLD,   /* It was built for an interface the system no longer has. */
    RUN_NO_MEMORY, /* run_need() says how much. */
} run_start_t;

typedef enum { RUN_OPEN, RUN_KEY, RUN_DRAW, RUN_CLOSE } run_call_t;

/* Fills the table at OS_TABLE_AT. Call once, before any app runs. */
void table_start(void);
uint32_t table_count(void);

/* Maps installed app `i`, takes its memory and starts its task. Nothing is called yet. */
run_start_t run_start(int i);
uint32_t run_need(const os_package_t *p); /* Total bytes, zero above the app limit. */

/* Starts a call. The last one has to be done. */
void run_open(int64_t now);
void run_key(const os_key_t *key, int64_t now);
void run_draw(int64_t now); /* Into run_layer(), from the columns it marks dirty. */
void run_close(void);

bool run_done(void);
bool run_used(void);    /* What the last key() returned. */
int64_t run_next(void); /* What the last draw() returned, never before its `now`. */
bool run_typing(void);  /* What the app last asked of os_typing. */

gfx_surface_t *run_layer(void);
const gfx_app_layer_t *run_scene_layer(void);

/* After close() has returned, or instead of waiting for a call that does not return. Takes the
 * task away, unless it is inside the system: then the device restarts. Gives back the memory and
 * everything the app left open. */
void run_end(void);

/* A direct switch can pass the previous layer to the next start. The caller
 * frees any layer left over if the switch is cancelled or refused. */
void run_end_to(void **layer);
run_start_t run_start_with_layer(int i, void **layer);

/* Seconds the game with this id was played: from opening to closing, added up when it closes. 0
 * before the first time. */
uint32_t run_played(const char *id);

/* The id of the app that was running when the device restarted without closing it. Once. */
bool run_crashed(char id[16]);
