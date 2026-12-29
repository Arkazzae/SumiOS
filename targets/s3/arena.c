/* See arena.h. The arena is an address, not a variable: it lies over buffers
 * that the player, the service tasks, Wi-Fi and the app host use in other
 * modes (tools/ram). Each of them has a switch or a question of its own, and
 * none knows about this file.
 *
 * A take stops them in this order: nothing new may start; the player and the
 * tunnel; the service tasks; then the TCP handles, while the link can still
 * carry their resets; Wi-Fi; the app page. A step that is done is not done
 * again. Once all are, every owner is asked again, and only then is the
 * arena written. */
#include "arena.h"
#include <string.h>
#include "app.h"
#include "package.h"
#include "playback.h"
#include "ram_plan.h"
#include "svc/room.h"
#include "svc/stack.h"
#include "svc/system.h"
#include "svc/tasks.h"
#include "svc/vpn.h"
#include "sumios/app.h"
#include "wifi/system.h"
#ifdef S3_BLE
#include "ble/system.h"
#endif

_Static_assert(S3_ARENA_STATE <= UINT16_MAX, "the size of the state is kept in 16 bits");
_Static_assert((int)S3_ARENA_STATE == (int)OS_STATE_MAX, "the state that an app may ask for");
_Static_assert(RAM_ARENA_SIZE >= OS_STATE_MAX + OS_BLOCK_MAX, "the most that an app may ask for");

/* The step a take has to do next. */
enum { NOT_TAKEN, TASKS, STACK, WIFI, PAGE, ASK, TAKEN };

static struct {
    uint32_t since; /* of the second call of a take */
    uint16_t state; /* the size asked for */
    uint8_t step;
    bool counts;    /* `since` is set */
} a;

/* From the linker, not RAM_ARENA_SIZE: with --room the plan moves the start
 * up, and this object may have been compiled with the product's header. */
static size_t whole(void)
{
    return (size_t)((uintptr_t)ram_arena_end - (uintptr_t)ram_arena);
}

/* Off the air at once, and their memory free. */
static bool radios_close(void)
{
#ifdef S3_BLE
    if (!s3_ble_close(S3_BLE_FOR_ARENA))
        return false;
#endif
    return s3_wifi_close(S3_WIFI_FOR_ARENA);
}

/* The others may start again. */
static void let_go(void)
{
    a.step = NOT_TAKEN;
    s3_wifi_open(S3_WIFI_FOR_ARENA);
#ifdef S3_BLE
    s3_ble_open(S3_BLE_FOR_ARENA);
#endif
    svc_vpn_resume(); /* also ends the hold on the tasks */
    s3_play_refuse(false);
}

/* Asks every owner. A task that has come back is cancelled by the question. */
static bool quiet(void)
{
    if (s3_play_open() || svc_tasks_end() || svc_heap_used())
        return false;
    svc_room_stats_t room = svc_room_stats();
    return !room.used && !room.waiting && !room.leases && !room.lent && !svc_stack_busy() &&
           radios_close();
}

s3_arena_t s3_arena_take(uint32_t now, size_t state)
{
    if (state > S3_ARENA_STATE || a.step == TAKEN || (a.step != NOT_TAKEN && state != a.state))
        return S3_ARENA_REFUSED;
    if (a.step == NOT_TAKEN) {
        a.counts = false;
        a.state = (uint16_t)state;
        a.step = TASKS;
        s3_play_refuse(true);
        svc_tasks_hold(true, NULL);
        s3_play_stop();
        svc_vpn_pause();
    } else if (!a.counts) {
        a.counts = true;
        a.since = now;
    } else if (now - a.since >= S3_ARENA_WAIT_MS) {
        let_go();
        return S3_ARENA_REFUSED;
    }
    if (a.step == TASKS && !svc_tasks_end())
        a.step = STACK;
    if (a.step == STACK) {
        svc_stack_drop();
        a.step = WIFI;
    }
    if (a.step == WIFI && radios_close())
        a.step = PAGE;
    /* The recall, and the library and the home frame read their data again. */
    if (a.step == PAGE && s3_app_buffer(OS_APP_PAGE))
        a.step = ASK;
    if (a.step != ASK || !quiet())
        return S3_ARENA_WAIT;
    memset(ram_arena, 0, whole());
    a.step = TAKEN;
    return S3_ARENA_READY;
}

void s3_arena_give(void)
{
    if (a.step == NOT_TAKEN)
        return;
    /* Before READY the memory may still have an owner. */
    if (a.step == TAKEN)
        memset(ram_arena, 0, whole());
    let_go();
}

/* Where the state starts, counted from the start of the arena, which the
 * plan aligns to 16. */
static size_t below(void)
{
    return (whole() - a.state) & ~(size_t)15;
}

void *s3_arena(size_t *size)
{
    bool taken = a.step == TAKEN;
    *size = taken ? below() : 0;
    return taken ? ram_arena : NULL;
}

void *s3_arena_state(void)
{
    return a.step == TAKEN ? ram_arena + below() : NULL;
}
