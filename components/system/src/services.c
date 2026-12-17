/* The parts of the app interface that are small enough to need no file of their own. */
#include <sys/time.h>
#include <time.h>

#include "cardos/system.h"
#include "esp_random.h"
#include "gfx/assets.h"
#include "system/services.h"

#define FIRST_DAY 1767225600LL /* Before 1 January 2026 the clock has not been set. */

const gfx_font_t *os_font(os_font_t font)
{
    static const gfx_font_t *const fonts[] = {
        &gfx_font_inter_12_500, &gfx_font_inter_12_600, &gfx_font_inter_14_500,
        &gfx_font_inter_14_600, &gfx_font_inter_15_500, &gfx_font_inter_15_600,
        &gfx_font_inter_17_600, &gfx_font_inter_19_700, &gfx_font_mono_13,
    };
    return (unsigned)font < sizeof fonts / sizeof *fonts ? fonts[font] : fonts[0];
}

/* The system clock holds the local time: there are no time zones yet. */
bool os_time(os_time_t *out)
{
    struct timeval now;
    app_hold();
    gettimeofday(&now, NULL);
    app_release();
    if (now.tv_sec < FIRST_DAY)
        return false;
    struct tm t;
    gmtime_r(&now.tv_sec, &t);
    *out = (os_time_t){
        .year = (int16_t)(t.tm_year + 1900),
        .month = (uint8_t)(t.tm_mon + 1),
        .day = (uint8_t)t.tm_mday,
        .weekday = (uint8_t)((t.tm_wday + 6) % 7),
        .hour = (uint8_t)t.tm_hour,
        .minute = (uint8_t)t.tm_min,
        .second = (uint8_t)t.tm_sec,
    };
    return true;
}

uint32_t os_random(void)
{
    return esp_random();
}

/* The home screen shows no cards yet. */
void os_card(const os_card_t *card)
{
    (void)card;
}
