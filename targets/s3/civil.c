#include "civil.h"
#include "app.h"
#include "preferences.h"
#include "shell/cities.h"
#include "shell/date.h"
#include <string.h>

/* Wall time and monotonic deadlines are separate. A cold boot has no
 * authoritative wall time until the user supplies one. */
static bool known;
static int64_t base, tick;
static s3_notice_t notices[S3_APP_COUNT];
static unsigned focus = S3_APP_COUNT;

void s3_wall_forget(void)
{
    known = false;
}

void s3_wall_update(int64_t now)
{
    tick = now;
}

int64_t s3_wall_utc(void)
{
    return known ? base + tick : INT64_MIN;
}

void s3_wall_set_utc(int64_t seconds)
{
    base = seconds * 1000000 - tick;
    known = true;
}

void s3_wall_set_us(int64_t utc_us)
{
    base = utc_us - tick;
    known = true;
}

int os_zone_offset(int64_t utc)
{
    return os_city_offset(s3_preferences()->city, utc);
}

bool s3_wall_local(unsigned city, os_time_t *out)
{
    if (!known || city >= CITY_COUNT || !out)
        return false;
    int64_t utc = (base + tick) / 1000000;
    int zone = os_city_offset(city, utc);
    int64_t local = utc + zone * 60;
    date_t date = date_of((int32_t)(local / 86400));
    *out = (os_time_t){
        .year = date.year, .month = date.month, .day = date.day, .weekday = date.weekday,
        .hour = local / 3600 % 24, .minute = local / 60 % 60, .second = local % 60,
        .zone = zone,
    };
    return true;
}

bool os_time(os_time_t *out)
{
    return s3_wall_local(s3_preferences()->city, out);
}

bool s3_wall_set(unsigned city, const char *digits, unsigned count)
{
    if (city >= CITY_COUNT)
        return false;
    if (!count)
        return known && s3_set_city(city);
    if (count != 12 || !digits)
        return false;
    int pairs[6] = {0};
    for (unsigned i = 0; i < count; ++i) {
        if (digits[i] < '0' || digits[i] > '9')
            return false;
        pairs[i/2] = pairs[i/2] * 10 + digits[i] - '0';
    }
    int year = pairs[0] * 100 + pairs[1], month = pairs[2], day = pairs[3];
    if (year < 2026 || year > 2099 || month < 1 || month > 12 || day < 1 ||
        day > city_days(year, month + 1, 1) - city_days(year, month, 1) ||
        pairs[4] > 23 || pairs[5] > 59)
        return false;
    int32_t local = city_days(year, month, day) * 1440 + pairs[4] * 60 + pairs[5];
    int32_t utc = city_utc(city, local);
    /* Reject the hour that the spring clock change skips. In autumn
     * city_utc picks the second occurrence of a repeated local time. */
    if (utc + city_offset(city, utc) != local || !s3_set_city(city))
        return false;
    s3_wall_set_utc((int64_t)utc * 60);
    return true;
}

static void copy(char *out, const char *text)
{
    size_t n = 0;
    if (text) {
        while (n < sizeof notices[0].title - 1 && text[n])
            ++n;
        while (n && ((unsigned char)text[n] & 0xc0) == 0x80)
            --n;
        memcpy(out, text, n);
    }
    out[n] = 0;
}

void s3_notice_focus(unsigned app)
{
    focus = app;
}

void os_card(const os_card_t *card)
{
    if (focus >= S3_APP_COUNT)
        return;
    s3_notice_t *n = &notices[focus];
    *n = (s3_notice_t){0};
    if (!card || ((card->start || card->end) && card->end <= card->start))
        return;
    copy(n->title, card->title);
    copy(n->line, card->line);
    copy(n->alert, card->alert);
    n->colour = card->colour;
    n->start = card->start;
    n->end = card->end ? card->end : INT64_MAX;
    n->active = true;
}

static s3_notice_t *front(void)
{
    s3_notice_t *best = &notices[0];
    for (unsigned i = 0; i < S3_APP_COUNT; ++i) {
        s3_notice_t *n = &notices[i];
        if (n->expired)
            return n;
        if (n->active && (!best->active || n->end < best->end))
            best = n;
    }
    return best;
}

const s3_notice_t *s3_notice(void)
{
    return front();
}

const s3_notice_t *s3_notice_at(unsigned app)
{
    return app < S3_APP_COUNT ? &notices[app] : NULL;
}

void s3_notice_dismiss(unsigned app)
{
    if (app < S3_APP_COUNT)
        notices[app].expired = false;
}

bool s3_notice_tick(int64_t now)
{
    bool alert = false;
    for (unsigned i = 0; i < S3_APP_COUNT; ++i) {
        s3_notice_t *n = &notices[i];
        /* While open, Clock handles its own alarm. Calendar reminders
         * still need to wake the display in every app. */
        if (!n->active || now < n->end || (i == S3_APP_CLOCK && focus == i))
            continue;
        n->active = false;
        n->expired = n->alert[0] != 0;
        alert |= n->expired;
    }
    return alert;
}

void s3_notice_ack(void)
{
    front()->expired = false;
}
