#pragma once

#include "sumios/system.h"
#include "app.h"

void s3_wall_forget(void);
void s3_wall_update(int64_t now);
int64_t s3_wall_utc(void); /* Microseconds, INT64_MIN if unknown. */
void s3_wall_set_utc(int64_t seconds);
void s3_wall_set_us(int64_t utc_us); /* Keeps the fraction of a second. */
bool s3_wall_set(unsigned city, const char *digits, unsigned count);
bool s3_wall_local(unsigned city, os_time_t *out);

/* One card per pinned package, then S3_CARD_NOTICES for apps on the
 * card, kept under their ids. Copy strings before releasing the MMU page. */
enum { S3_CARD_NOTICES = 4, S3_NOTICES = S3_APP_COUNT + S3_CARD_NOTICES };
void s3_notice_focus(unsigned app);
/* The open app is on the card, under this id, until the next focus. */
void s3_notice_focus_card(const char *id);
/* The id of the app on the card that owns card `app`, NULL for a pinned
 * package's. An empty id for a card never used. */
const char *s3_notice_owner(unsigned app);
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
const s3_notice_t *s3_notice_at(unsigned app);
void s3_notice_dismiss(unsigned app);
bool s3_notice_tick(int64_t now);
void s3_notice_ack(void);
