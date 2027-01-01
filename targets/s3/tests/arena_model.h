/* The arena as an app's launch sees it (../arena.h), for a computer: it waits
 * as many turns as the test says, then answers. Any use out of order ends the
 * test. The page belongs to the take from its first call, so that is when it
 * is spoiled here, although the chip writes to it only at READY. Included by
 * one file of a test. */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../app.h"
#include "../arena.h"
#include "../send.h"
#include "../g0.h"
#include "package.h"
#include "sumios/app.h"

enum { ARENA_GUARD = 64, ARENA_SPOILED = 0xEE };

static struct {
    int turns;     /* WAIT this often, */
    bool refuse;   /* then REFUSED instead of READY. */
    size_t room;   /* The block's size when not 0. */
    int64_t clock; /* The latest `now`: a turn asks once. */
    size_t asked;
    int left, takes, gives, readies;
    bool taking, taken, sends, emulator, in_call;
    _Alignas(16) uint8_t block[OS_BLOCK_MAX + ARENA_GUARD], state[S3_ARENA_STATE + ARENA_GUARD];
} arena = {.clock = -1};

/* The other tables of the open app's package, for os_become. xip.c looks for
 * them among the constants that it has mapped. */
static const os_app_t *arena_tables[4];

bool s3_library_table(const os_app_t *app)
{
    for (unsigned i = 0; i < sizeof arena_tables / sizeof *arena_tables; ++i)
        if (app && app == arena_tables[i])
            return true;
    return false;
}

static void arena_must(bool ok, const char *what)
{
    if (ok)
        return;
    fprintf(stderr, "arena: %s\n", what);
    exit(1);
}

static bool arena_all(const uint8_t *p, size_t n, uint8_t value)
{
    while (n--)
        if (*p++ != value)
            return false;
    return true;
}

s3_arena_t s3_arena_take(uint32_t now, size_t bytes)
{
    arena_must(!arena.taken, "taken twice");
    arena_must(bytes <= S3_ARENA_STATE, "a state above the limit");
    arena_must(!arena.taking || (int64_t)now > arena.clock, "asked twice in one turn");
    if (!arena.taking) {
        arena.taking = true;
        arena.left = arena.turns;
        arena.asked = bytes;
        ++arena.takes;
    }
    arena_must(bytes == arena.asked, "another state in the same take");
    arena.clock = now;
    uint8_t *all = s3_app_buffer(OS_APP_PAGE);
    arena_must(all != NULL, "the page is not free for the take");
    memset(all, ARENA_SPOILED, OS_APP_PAGE);
    if (arena.left && arena.left--)
        return S3_ARENA_WAIT;
    arena.taking = false;
    if (arena.refuse)
        return S3_ARENA_REFUSED;
    arena.taken = true;
    ++arena.readies;
    memset(arena.block, 0, OS_BLOCK_MAX);
    memset(arena.state, 0, S3_ARENA_STATE);
    memset(arena.block + OS_BLOCK_MAX, ARENA_SPOILED, ARENA_GUARD);
    memset(arena.state + S3_ARENA_STATE, ARENA_SPOILED, ARENA_GUARD);
    return S3_ARENA_READY;
}

void s3_arena_give(void)
{
    if (!arena.taking && !arena.taken)
        return; /* As arena.c, and not counted. */
    arena_must(!arena.sends, "given back while CPU1 may send");
    if (arena.taken)
        arena_must(arena_all(arena.block + OS_BLOCK_MAX, ARENA_GUARD, ARENA_SPOILED) &&
                   arena_all(arena.state + S3_ARENA_STATE, ARENA_GUARD, ARENA_SPOILED), "written behind its end");
    arena.taking = arena.taken = false;
    ++arena.gives;
}

void *s3_arena(size_t *size)
{
    *size = !arena.taken ? 0 : arena.room ? arena.room : OS_BLOCK_MAX;
    return arena.taken ? arena.block : NULL;
}

#if S3_SEND
/* send.h. Its memory has other owners until the arena is taken. */
void s3_g0_enter(void)
{
    arena_must(!arena.in_call, "nested emulator call");
    arena.in_call = arena.emulator;
}
bool s3_g0_leave(void)
{
    bool resume = arena.in_call;
    arena.in_call = false;
    return resume;
}
bool s3_send_line(unsigned y, const uint16_t *line) { (void)y; (void)line; return false; }
void s3_send_acquire(void) {}
bool s3_send_ready(void) { return true; }

void s3_send_open(bool emulator)
{
    arena.emulator = emulator;
    arena_must(arena.taken && !arena.sends, "CPU1 may not send yet");
    arena.sends = true;
}

void s3_send_close(void)
{
    arena_must(arena.sends, "closed twice");
    arena_must(!arena.in_call, "monitor still armed on close");
    arena.emulator = false;
    arena.sends = false;
}
#endif

void *s3_arena_state(void)
{
#if S3_SEND
    arena_must(!arena.taken || arena.sends, "the app opens first");
#endif
    return arena.taken ? arena.state : NULL;
}
