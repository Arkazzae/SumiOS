/* The system's part of the start: decide, and hand over to the stage. */
#include "start.h"
#include "../boot/loader/pick.h"
#include "../boot/loader/trial.h"
#include "../update/ota.h"

#define REG(a) (*(volatile uint32_t *)(a))

/* The guest's stage, a program of its own (stage.ld), as bytes in flash. */
extern __attribute__((noreturn)) void guest_jump(void);

/* Runs from flash, which the loader has mapped, on the system's stack.
 * Nothing is set up yet but BSS. */
__attribute__((noinline)) void s3_guest_decide(uint32_t word, uint32_t pick)
{
    enum { UPDATE = 0x6000800c, TAKE = 1u << 31, LOW = 0x60008010, HIGH = 0x60008014,
           CAUSE = 0x60008038, OPTIONS = 0x60008000 };
    REG(UPDATE) |= TAKE;
    /* The count is latched within two ticks of the slow clock. */
    for (unsigned tries = 10000; --tries;)
        (void)REG(UPDATE);
    uint32_t now = REG(LOW) >> 16 | REG(HIGH) << 16, next;
    guest_way_t way;
    if (pick == PICK_GUEST) {
        /* A fresh selection in this very boot, not an RTC restart request. */
        way = GUEST_TO_GUEST;
        next = guest_word_make(GUEST_RUNS, 1, now);
    } else if (pick == PICK_HOME || pick == PICK_SETTINGS || pick == PICK_FILES || pick == PICK_MENU) {
        /* Esc intercepted a restart. Still disarm the guest's watchdog. */
        way = GUEST_TO_SYSTEM;
        next = 0;
    } else {
        way = guest_next(word, REG(CAUSE) & 63, now, &next);
    }
    const ota_running_t *r = OTA_RUNNING;
    if (way == GUEST_TO_GUEST && (r->slot != OTA_A || (r->state != OTA_STABLE && r->state != OTA_FACTORY))) {
        way = GUEST_TO_SYSTEM;
        next = guest_word_make(GUEST_BACK, 0, GUEST_BACK_TRIAL);
    }
    GUEST_STORE = next;
    guest_watchdog_stop(); /* Also for older loaders and starts without a menu. */
    if (way == GUEST_TO_SYSTEM)
        return;
    s3_confirm_boot(); /* And its watchdog off. */
    *S3_STOPS = s3_stops_word(S3_WANTED);
    if (way == GUEST_TO_GUEST)
        guest_jump();
    REG(OPTIONS) |= 1u << 31;
    for (;;) {}
}

void s3_guest_boot(void)
{
    uint32_t word = GUEST_STORE;
    uint32_t pick = PICK_LATER;
#ifdef S3_RAM_PLAN
    pick = s3_boot_pick;
#endif
    if (word || pick == PICK_GUEST)
        s3_guest_decide(word, pick);
}
