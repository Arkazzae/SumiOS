/* The parts of the app interface that are small enough to need no file of their own. */
#include <string.h>
#include <sys/lock.h>
#include <sys/time.h>
#include <time.h>

#include "sumios/system.h"
#include "esp_random.h"
#include "package.h"
#include "shell/cities.h"
#include "system/apps.h"
#include "system/services.h"
#include "system/settings.h"

#define FIRST_DAY 1767225600LL /* Before 1 January 2026 the clock has not been set. */

/* The system clock holds UTC. The city in the settings makes it local, here and nowhere else. */
bool os_time(os_time_t *out)
{
    struct timeval now;
    app_hold();
    gettimeofday(&now, NULL);
    app_release();
    if (now.tv_sec < FIRST_DAY)
        return false;
    int zone = city_offset(settings_current()->city, (int32_t)(now.tv_sec / 60));
    time_t local = now.tv_sec + zone * 60;
    struct tm t;
    gmtime_r(&local, &t);
    *out = (os_time_t){
        .year = (int16_t)(t.tm_year + 1900),
        .month = (uint8_t)(t.tm_mon + 1),
        .day = (uint8_t)t.tm_mday,
        .weekday = (uint8_t)((t.tm_wday + 6) % 7),
        .hour = (uint8_t)t.tm_hour,
        .minute = (uint8_t)t.tm_min,
        .second = (uint8_t)t.tm_sec,
        .zone = (int16_t)zone,
    };
    return true;
}

int os_zone_offset(int64_t utc)
{
    return os_city_offset(settings_current()->city, utc);
}

uint32_t os_random(void)
{
    return esp_random();
}

/* The last card of the app in front, until the screen task takes it. */
static _lock_t card_lock;
static card_post_t posted;
static bool card_waits;

static void card_text(char *to, const char *from)
{
    size_t n = from ? strnlen(from, CARD_TEXT - 1) : 0;
    memcpy(to, from ? from : "", n);
    to[n] = 0;
}

void os_card(const os_card_t *card)
{
    app_hold();
    const os_package_t *app = apps_mapped();
    if (app) {
        _lock_acquire(&card_lock);
        memset(&posted, 0, sizeof posted);
        memcpy(posted.id, app->id, sizeof posted.id);
        posted.gone = !card;
        if (card) {
            card_text(posted.title, card->title);
            card_text(posted.line, card->line);
            card_text(posted.alert, card->alert);
            /* Only a constant of the app stays readable after it closes, in the view of its
             * package. */
            uintptr_t at = (uintptr_t)card->picture - OS_APP_DATA, size = 96 * 96 * 2;
            if (card->picture && at < app->size && app->size - at >= size && !(at & 1))
                posted.picture = (const uint16_t *)(const void *)((const uint8_t *)app + at);
            posted.colour = card->colour;
            posted.start = card->start;
            posted.end = card->end;
        }
        card_waits = true;
        _lock_release(&card_lock);
    }
    app_release();
}

bool card_take(card_post_t *out)
{
    _lock_acquire(&card_lock);
    bool waits = card_waits;
    if (waits)
        *out = posted;
    card_waits = false;
    _lock_release(&card_lock);
    return waits;
}
