#pragma once

#include "sumios/system.h"

void s3_wall_forget(void);
void s3_wall_update(int64_t now);
int64_t s3_wall_utc(void); /* Microseconds, INT64_MIN if unknown. */
void s3_wall_set_utc(int64_t seconds);
void s3_wall_set_us(int64_t utc_us); /* Keeps the fraction of a second. */
bool s3_wall_set(unsigned city, const char *digits, unsigned count);
bool s3_wall_local(unsigned city, os_time_t *out);

/* One card per package. Copy strings before releasing the MMU page. */
void s3_notice_focus(unsigned app);
typedef struct {
    char title[64], line[64], alert[64];
    uint16_t colour;
    int64_t start, end;
    bool active, expired;
} s3_notice_t;
const s3_notice_t *s3_notice(void);
const s3_notice_t *s3_notice_at(unsigned app);
void s3_notice_dismiss(unsigned app);
bool s3_notice_tick(int64_t now);
void s3_notice_ack(void);
