/* The service hooks on the Cardputer build: randomness from the chip's
 * generator, the wall clock from civil.c and SNTP into it. */
#include "board.h"
#include "net.h"
#include "svc.h"
#include "play.h"
#include "system/services.h"
#include "../civil.h"
#include "../vault.h"

static bool seeded;

void svc_random(void *out, size_t size)
{
    /* The stack's generator was keyed from the chip at start, so it is
     * still strong if a later read of the chip fails. Without a seed the
     * network never started and no connection can open. */
    if (!vault_random(out, size) && seeded)
        ip_random(svc_net_stack(), out, size);
}

int64_t svc_utc(void)
{
    int64_t us = s3_wall_utc();
    return us == INT64_MIN ? 0 : us / 1000000;
}

static void set_time(void *context, int64_t utc_us)
{
    (void)context;
    s3_wall_set_us(utc_us);
}

void svc_board_start(uint32_t now)
{
    /* The last forecast from the store, readable before any request. */
    weather_start();
    /* Addresses in a play list stream from the room (play.c). */
    svc_play_start();
    uint8_t seed[32];
    if (!vault_random(seed, sizeof seed))
        return;
    svc_net_start(seed, set_time, now);
    vault_wipe(seed, sizeof seed);
    seeded = true;
}
