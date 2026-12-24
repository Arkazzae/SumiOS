/* Time and random numbers for the supplicant. */
#include "utils/includes.h"
#include "utils/common.h"
#include "../../boot/loader/sha256.h"
#include "../kernel.h"
#include "../osi.h"

wpa_facts_t wpa_facts;

int os_get_time(struct os_time *t)
{
    uint64_t us = vk_now();
    t->sec = us / 1000000;
    t->usec = us % 1000000;
    return 0;
}

void os_sleep(os_time_t sec, os_time_t usec)
{
    vk_sleep((uint32_t)(sec * 1000 + (usec + 999) / 1000));
}

/* Twice the bits that come out go in, and the reads are a microsecond apart:
 * the generator needs 0.2 us to take in new noise from the radio, which is on
 * whenever a key is made. A generator that stands still is an error. */
int os_get_random(unsigned char *buf, size_t len)
{
    enum { WORDS = 16, APART = 240 };
    uint32_t last = vo_port_random();
    while (len) {
        s3_sha256_t h;
        u8 digest[32];
        bool stuck = false;
        s3_sha256_begin(&h);
        for (unsigned i = 0; i < WORDS; ++i) {
            for (uint32_t since = vk_port_cycles(); vk_port_cycles() - since < APART;)
                ;
            uint32_t word = vo_port_random();
            stuck |= word == last;
            s3_sha256_add(&h, &word, sizeof word);
            last = word;
        }
        s3_sha256_end(&h, digest);
        size_t used = len < sizeof digest ? len : sizeof digest;
        if (!stuck)
            os_memcpy(buf, digest, used);
        forced_memzero(&h, sizeof h);
        forced_memzero(digest, sizeof digest);
        if (stuck) {
            ++wpa_facts.stuck;
            return -1;
        }
        buf += used;
        len -= used;
    }
    return 0;
}

/* Left out: joining by push button. */
struct wps_sm_funcs;
struct wps_sm_funcs *wps_get_wps_sm_cb(void);
struct wps_sm_funcs *wps_get_wps_sm_cb(void) { return NULL; }
