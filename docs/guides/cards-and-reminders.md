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

Work out how far away it is and add that to `now`:

```c
os_time_t t;
if (os_time(&t)) {
    int minutes = 18 * 60 + 30 - (t.hour * 60 + t.minute);
    if (minutes > 0)
        os_card(&(os_card_t){.title = "Dentist", .line = "18:30", .alert = "Time to go",
                             .colour = gfx_rgb(80, 120, 230), .start = now,
                             .end = now + minutes * 60000000LL - t.second * 1000000LL});
}
```

An app has one card, so with several reminders it shows the nearest and sets the next one when it opens again. [Calendar](../../apps/calendar/app.c) works that way.

## Try it

The simulator lists the card's texts under **Home screen card**. In a [test](test-an-app.md), `stage_home_card()` gives it back. Neither rings at the end: only a device does.

All fields are at [`os_card_t`](../reference/system.md#os_card_t).
