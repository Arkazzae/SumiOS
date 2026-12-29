/* The system's part of the start: decide, and hand over to the stage. */
#include "start.h"
#include "../boot/loader/trial.h"
#include "../update/ota.h"

#define REG(a) (*(volatile uint32_t *)(a))

/* The guest's stage, a program of its own (stage.ld), as bytes in flash. */
extern __attribute__((noreturn)) void guest_jump(void);

/* Runs from flash, which the loader has mapped, on the system's stack.
 * Nothing is set up yet but BSS. */
__attribute__((noinline)) void s3_guest_decide(uint32_t word)
{
    enum { UPDATE = 0x6000800c, TAKE = 1u << 31, LOW = 0x60008010, HIGH = 0x60008014,
           CAUSE = 0x60008038, OPTIONS = 0x60008000 };
    REG(UPDATE) |= TAKE;
    /* The count is latched within two ticks of the slow clock. */
    for (unsigned tries = 10000; --tries;)
        (void)REG(UPDATE);
    uint32_t now = REG(LOW) >> 16 | REG(HIGH) << 16, next;
    guest_way_t way = guest_next(word, REG(CAUSE) & 63, now, &next);
    const ota_running_t *r = OTA_RUNNING;
    if (way == GUEST_TO_GUEST && (r->slot != OTA_A || (r->state != OTA_STABLE && r->state != OTA_FACTORY))) {
        way = GUEST_TO_SYSTEM;
        next = guest_word_make(GUEST_BACK, 0, GUEST_BACK_TRIAL);
    }
    GUEST_STORE = next;
    /* The guest may have left the RTC's watchdog on: a restart by ESP-IDF
     * arms it, and a reset of the CPU does not stop it. */
    REG(0x600080b0) = 0x50d83aa1;
    REG(0x60008098) = 0;
    REG(0x600080b0) = 0;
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
    if (word)
        s3_guest_decide(word);
}
