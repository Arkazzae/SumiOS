/* G0 while an emulator owns the arena. Only CPU1 keeps time here. CCOUNT
 * wraps in 18 seconds at 240 MHz, so latch the long hold once it is due. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { G0_DEBOUNCE_MS = 25, G0_HOLD_MS = 2000 };
typedef struct {
    uint32_t edge, since, call;
    bool raw, down, ready, due;
} g0_t;

enum { G0_NONE, G0_HOME, G0_RESTART };

/* An odd number identifies one uninterrupted stretch of emulator code.
 * An even one means system or storage code. A new call or an I/O boundary
 * cancels the elapsed time, including between release and debounce. */
static inline __attribute__((always_inline)) unsigned
g0_sample(g0_t *g, bool low, uint32_t now, uint32_t per_ms, uint32_t call)
{
    if (g->raw != low) {
        g->raw = low;
        g->edge = now;
    }
    if (g->call != call) {
        g->call = call;
        g->since = now;
        g->due = false;
    }
    if (g->down && low && (call & 1) && now - g->since >= G0_HOLD_MS * per_ms)
        g->due = true;
    if (now - g->edge < G0_DEBOUNCE_MS * per_ms)
        return G0_NONE;
    if (!low)
        g->ready = true; /* ignore a button held on entry */
    if (!g->ready || g->down == low)
        return G0_NONE;
    g->down = low;
    if (!low)
        return g->due ? G0_RESTART : G0_NONE;
    g->since = now;
    g->due = false;
    return G0_HOME;
}

/* CPU0 brackets emulator callbacks. Leave also suspends the monitor's
 * restart permission for storage and reports whether to re-enter. */
#if S3_SEND
void s3_g0_enter(void);
bool s3_g0_leave(void);
bool s3_g0_home(void);
#else
static inline void s3_g0_enter(void) {}
static inline bool s3_g0_leave(void) { return false; }
static inline bool s3_g0_home(void) { return false; }
#endif
