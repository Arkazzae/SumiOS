#pragma once

#include "sumios/system.h"
#include "app.h"

void s3_wall_forget(void);
void s3_wall_update(int64_t now);
int64_t s3_wall_utc(void); /* Microseconds, INT64_MIN if unknown. */
void s3_wall_set_utc(int64_t seconds);
void s3_wall_set_us(int64_t utc_us); /* Keeps the fraction of a second. */
/* The owner's switch: whether the network or a computer may correct a clock
 * that is set. On until it is turned off. */
bool s3_wall_automatic(void);
bool s3_wall_set_automatic(bool on);
/* A computer's time. Taken when the clock is not set, or when it is wrong by
 * more than two seconds and the switch is on, and only from `earliest`, in
 * seconds, to the end of 2099. True when it was. */
bool s3_wall_offer(int64_t utc_us, int64_t earliest);
bool s3_wall_set(unsigned city, const char *digits, unsigned count);
bool s3_wall_local(unsigned city, os_time_t *out);

/* Cards of the apps, each kept under the id of the app that posted it,
 * for as many apps at a time as the shell shows. */
enum { S3_NOTICES = 4 };
/* The open app, until the next focus. NULL with none open. */
void s3_notice_focus(const char *id);
/* The id of the app that owns card `i`, empty for one never used. */
const char *s3_notice_owner(unsigned i);
/* Packed to whole words, without padding: the times come first and are
 * read as two words, which the S3 does at any word address. */
typedef struct __attribute__((packed, aligned(4))) {
    int64_t start, end;
    char title[64], line[64], alert[64];
    uint16_t colour;
    bool active, expired;
} s3_notice_t;
_Static_assert(sizeof(s3_notice_t) == 212, "notice without padding");
const s3_notice_t *s3_notice(void);
const s3_notice_t *s3_notice_at(unsigned i);
void s3_notice_dismiss(unsigned i);
/* The cards that have ended just now and ring, a bit for each. */
unsigned s3_notice_tick(int64_t now);
void s3_notice_ack(void);
