# Cards and reminders

A card keeps something of your app on the home screen after it has closed: a timer that runs, the next appointment, a score.

<!-- frame
typedef struct { int count; int score; bool running; int64_t end; } state_t;
enum { MINUTE = 60000000 };
-->

## A timer that rings

Once the card is there and your app has closed, the system does the rest. It empties the ring, and at `end` it shows `alert` with a sound, also over another app. While your own app is open, it rings itself, as below: [`alert`](../reference/system.md#os_card_t) says where the builds differ.

```c
#include <stdio.h>

#include "sumios.h"

#define MINUTE 60000000LL

typedef struct {
    int64_t end; /* On the clock of `now`, 0 when no timer runs. */
} tea_t;

static void open(void *app, int64_t now)
{
    tea_t *t = app;
    if (os_load("end", &t->end, sizeof t->end) != sizeof t->end || t->end <= now ||
        t->end > now + 3 * MINUTE)
        t->end = 0;
}

static void close(void *app)
{
    tea_t *t = app;
    os_save("end", &t->end, sizeof t->end);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    tea_t *t = app;
    if (key->code != OS_KEY_ENTER)
        return false;
    if (key->kind != OS_PRESS)
        return true;
    if (t->end) {
        t->end = 0;
        os_card(NULL);
    } else {
        t->end = now + 3 * MINUTE;
        os_card(&(os_card_t){.title = "Tea", .line = "3 minutes", .alert = "Tea is ready",
                             .colour = gfx_rgb(220, 120, 40), .start = now, .end = t->end});
    }
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    tea_t *t = app;
    if (t->end && t->end <= now) {
        t->end = 0;
        os_tone(1760, 400);
    }
    int64_t left = t->end ? (t->end - now + 999999) / 1000000 : 0;
    char text[16];
    snprintf(text, sizeof text, "%d:%02d", (int)(left / 60), (int)(left % 60));
    gfx_number_style_t style = {GFX_FX(72), GFX_CENTER, true, {0xFFFF, 255}};
    gfx_clear(s, gfx_rgb(90, 40, 10));
    gfx_number(s, GFX_FX(120), GFX_FX(92), text, &style);
    return t->end ? t->end - (left - 1) * 1000000 : OS_NEVER;
}

const os_app_t app_tea = {SUMIOS_API, sizeof(tea_t), open, close, key, draw};
```

A restart removes every card, and `now` starts again from a small number. The app above then usually drops the timer, because its end is too far away. If a timer has to survive that, save the time of day as well and put the card back in `open`, as [Clock](../../apps/clock/app.c) does.

## A card that stays

Leave `start` and `end` at 0:

```c
char line[24];
snprintf(line, sizeof line, "Best today: %d", a->score);
os_card(&(os_card_t){.title = "Snake", .line = line, .colour = gfx_rgb(40, 160, 80)});
```

Remove it with `os_card(NULL)` when it stops being true. There is room for the cards of four apps, and a fifth pushes out the oldest.

## A reminder at a time of day

A card is gone after a restart, and it rings at a distance from now. Something that belongs to a day and an hour is a [notification](../reference/system.md#os_notify): the system keeps it while your app is closed and the device off. It takes the time in UTC, so turn the date around first:

```c
/* Seconds since 1970 in UTC of a local date and time. */
static int64_t utc_of(int year, int month, int day, int minutes)
{
    static const int before[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    int y = year - (month < 3);
    int64_t days = (year - 1970) * 365LL + (y / 4 - y / 100 + y / 400) - 477 + before[month - 1] + day - 1;
    int64_t local = days * 86400 + minutes * 60;
    return local - os_zone_offset(local) * 60;
}
```

```c
os_notify(&(os_notice_t){.title = "Dentist", .line = "At 18:30, take the card",
                         .at = utc_of(2027, 1, 14, 18 * 60 + 15), .tag = 7});
```

The tag is your own number for this reminder. When the dentist moves the visit, post it again with the same tag, and `os_notify_cancel(7)` takes it back. An app may have eight that wait. [Calendar](../../apps/calendar/app.c) posts the next eight each time it reads its events.

Use the card for what lasts and is worth a look, and the notification for the moment something happens. Give only one of them the sound: a card with an `alert` leaves a notification by itself.

## Try it

The simulator lists the card's texts under **Home screen card**. In a [test](test-an-app.md), `stage_home_card()` gives it back. Neither rings at the end: only a device does. The simulator lists what you posted under **Notifications**, and `stage_notice()` gives it to a test.

All fields are at [`os_card_t`](../reference/system.md#os_card_t) and [`os_notice_t`](../reference/system.md#os_notice_t).
