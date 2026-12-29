#include "start.h"
#include "../boot/loader/trial.h"

guest_way_t guest_next(uint32_t word, uint32_t cause, uint32_t now, uint32_t *next)
{
    enum { DEEP_SLEEP = 5 };
    unsigned kind = word >> 18 & 3, starts = word >> 16 & 3;
    *next = 0;
    if (word >> 20 != guest_word_make(0, 0, 0) >> 20)
        return GUEST_TO_SYSTEM;
    /* Power, the button and the USB host's reset open the system, whatever
     * the word says: the host's reset leaves it. */
    if (!s3_stop_cause(cause) && !(cause == DEEP_SLEEP && kind == GUEST_RUNS))
        return GUEST_TO_SYSTEM;
    switch (kind) {
    case GUEST_ASKED:
        starts = 0;
        break;
    case GUEST_RUNS:
        if (cause == DEEP_SLEEP || ((now - word) & 0xffff) >= GUEST_SETTLED)
            starts = 0;
        if (starts >= GUEST_STARTS) {
            *next = guest_word_make(GUEST_BACK, 0, GUEST_BACK_STOPPED);
            return GUEST_TO_RESTART;
        }
        break;
    case GUEST_BACK: /* For the system to read. */
        *next = word;
        return GUEST_TO_SYSTEM;
    default:
        return GUEST_TO_SYSTEM;
    }
    *next = guest_word_make(GUEST_RUNS, starts + 1, now);
    return GUEST_TO_GUEST;
}
