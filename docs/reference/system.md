# System

[`sumios/system.h`](../../sdk/include/sumios/system.h): fonts, time, cities, saved values, the card on the home screen, tones, the motion sensor.

<!-- frame
typedef struct { int count; bool sound; int64_t end; struct { uint8_t version; uint16_t best; } is; } state_t;
-->

## os_font

```c
const gfx_font_t *os_font(os_font_t font);
```

Returns a font for [`gfx_text`](gfx-text.md#gfx_text). It is a constant of the system, so there is nothing to free.

| `font` | Size | Weight |
| --- | --- | --- |
| `OS_FONT_12` (0), `OS_FONT_12_BOLD` (1) | 12 px | 500, 600 |
| `OS_FONT_14` (2), `OS_FONT_14_BOLD` (3) | 14 px | 500, 600 |
| `OS_FONT_15` (4), `OS_FONT_15_BOLD` (5) | 15 px | 500, 600 |
| `OS_FONT_17_BOLD` (6) | 17 px | 600 |
| `OS_FONT_19_BOLD` (7) | 19 px | 700 |
| `OS_FONT_MONO_13` (8) | 13 px, each character 8 px wide | 500 |

Any other number gives `OS_FONT_12` on the device and stops the app in the simulator with `there is no such font`. For larger text there is only [`gfx_number`](gfx-text.md#gfx_number).

## os_time_t

```c type
typedef struct {
    int16_t year;
    uint8_t month, day;
    uint8_t weekday;
    uint8_t hour, minute, second;
    int16_t zone;
} os_time_t;
```

`month` and `day` count from 1. `weekday` is 0 on Monday and 6 on Sunday. `zone` is how many minutes local time is ahead of UTC, summer time included.

## os_time

```c
bool os_time(os_time_t *out);
```

Gives the local time in the city chosen in Settings.

**Returns** `false` while the device does not know the time, and leaves `out` alone. That is so after the power was off, until Wi-Fi, the USB Portal or the user sets the clock. Always handle it.

```c
os_time_t t;
char text[8] = "--:--";
if (os_time(&t))
    snprintf(text, sizeof text, "%d:%02d", t.hour, t.minute);
```

To redraw on the minute, return `now + (60 - t.second) * 1000000` from `draw`.

## os_language

```c
const char *os_language(void);
```

Returns the language of the device as two small letters, such as `"en"` or `"pl"`. It does not change while an app is open. Pass it to the functions made from your [text files](../guides/languages.md).

## os_city_name

```c
const char *os_city_name(int city);
```

Returns the name of one of the 85 cities the system knows, in the device's language, and `NULL` for a number outside 0 to 84. A city keeps its number, so an app can save it.

```c
for (int city = 0; os_city_name(city); city++)
    a->count++;
```

## os_city_find

```c
int os_city_find(const char *typed, int from);
```

Returns the first city from number `from` on whose name starts with `typed`, or -1. The name in the device's language and the English one both count, and case and accents do not: `krak` finds Kraków. `NULL` gives -1. For the next match, call it again with the result plus 1.

## os_city_offset

```c
int os_city_offset(int city, int64_t utc);
```

Returns how many minutes the city is ahead of UTC at `utc`, in seconds since 1970, summer time included. An unknown city gives 0.

## os_zone_offset

```c
int os_zone_offset(int64_t utc);
```

Returns the same for the city chosen in Settings. Use it for a date in another season, when `os_time_t.zone` is not the right one. **Interface 3** and later.

## os_save

```c
bool os_save(const char *name, const void *data, size_t size);
```

Keeps a small value, such as a setting or a high score, after the app closes and the device is off.

**Arguments**

- `name`: 1 to 15 bytes. Every app has names of its own.
- `data`: copied, so it may change at once.
- `size`: 0 to 1024 bytes. 0 removes the value, like [`os_forget`](#os_forget).

**Returns** `true` when the value is accepted. `false`: a wrong name or size, no room, or flash has failed.

The value waits in memory and is written to flash 750 ms after the last change, and at most 5 s later during continuous changes. Saving a value that has not changed writes nothing. If flash fails, values stay in memory until a restart, and the home screen says so. It also says when there was no room for what an app saved in `close`.

All apps share 12 KB with the system's settings.

In tests and in the simulator a bad name or size stops the app with the reason. The simulator keeps at most 32 values.

```c
a->is.version = 1;
if (!os_save("settings", &a->is, sizeof a->is))
    a->sound = false; /* Show that it is not saved. */
```

## os_load

```c
size_t os_load(const char *name, void *data, size_t size);
```

Reads a saved value.

**Returns** the size of the **saved** value, which can be more than `size`, and 0 when there is none. At most `size` bytes are copied. Without a value `data` stays as it was, so set the defaults first.

An update of your app meets values from the old one. Compare the size and a version number before you use them:

```c
struct { uint8_t version; uint16_t best; } saved;
if (os_load("settings", &saved, sizeof saved) == sizeof saved && saved.version == 1)
    a->is.best = saved.best;
```

## os_forget

```c
void os_forget(const char *name);
```

Removes a saved value. Nothing happens when there is none. **Interface 3** and later.

## os_card_t

```c type
typedef struct {
    const char *title, *line;
    const uint16_t *picture;
    uint16_t colour;
    int64_t start, end;
    const char *alert;
} os_card_t;
```

What the app shows on the home screen after it has closed.

- `title`, `line`: the two lines. Both are required: the simulator stops the app when one is `NULL`. The home screen shows at most 47 bytes of each.
- `picture`: 96 × 96 pixels in RGB565, or `NULL`. It has to be a `const` in the app, because the memory of the app is gone when the card shows. Without a picture the card has a ring with the time left, or the first letter of the title when it has no `end`. The device ignores `picture`.
- `colour`: RGB565, the main colour of the card.
- `start`, `end`: on the clock of `now`. The ring empties between them. 0 for both keeps the card until the app or a restart removes it.
- `alert`: `NULL`, or what the card says at its end, with a sound. A card without one disappears at its end. The alert also shows while your app is open.

## os_card

```c
void os_card(const os_card_t *card);
```

Puts the app's card on the home screen, in place of its last one. `NULL` removes it. The texts are copied.

There is no result. The home screen has room for four apps, and a fifth takes the place of the oldest. A restart removes all cards.

```c
char line[24];
snprintf(line, sizeof line, "%d minutes", a->count);
os_card(&(os_card_t){.title = "Tea", .line = line, .colour = gfx_rgb(220, 120, 40),
                     .start = now, .end = now + a->count * 60000000LL, .alert = "Tea is ready"});
```

## os_notice_t

```c type
typedef struct {
    const char *title;
    const char *line;
    int64_t at;
    uint16_t tag;
} os_notice_t;
```

Something to tell the owner. Start from zeros and set what you need, so that a field added later has a value.

- `title`: required. The system shows at most 47 bytes of each text, cut at a whole character.
- `line`: the second line, or `NULL`.
- `at`: when, in seconds since 1970 in **UTC**, or 0 for now. It is not the clock of `now`. The time of the day in [`os_time`](#os_time) is local: take off [`os_zone_offset`](#os_zone_offset) minutes.
- `tag`: your number for it. A later one with the same tag takes the place of this one, also when this one has already come. 0 for none.

## os_notify

```c
bool os_notify(const os_notice_t *notice);
```

Posts a notification. With `at` it is kept while the app is closed and the device is off. When it comes, a banner shows for a moment over whatever is on the screen, with a short sound, and the notification stays in **Notifications** until it is read or the device restarts. The texts are copied.

**Returns** `false` when it is not kept: no title, `at` while the time is not known, eight of this app waiting already, sixteen of all apps together, no room to save it, or the owner has muted the app.

- A time that has passed counts as now, and the notification keeps that time. One that was due while the device was off comes at the start.
- While your app is open, one for now goes only to the list: the owner is looking at the app. One with a time shows its banner.
- An app gets one banner with a sound in 30 seconds. What comes sooner goes only to the list, and an app that posts in a loop pushes out only its own.
- There is no banner and no sound while a game or an emulator is open, while the microphone records, and when the owner chose **Do not disturb**. The notification is in the list all the same.
- Posting the same one again changes nothing, so an app may post all it knows whenever it opens.

In tests [`stage_notice()`](../../tools/stage/stage.h) gives back what waits and what came, and the simulator lists it under **Notifications**. Neither shows a banner.

A function of 0.1.0-alpha.10 and later: an app that calls it does not start on an older system.

```c
os_notify(&(os_notice_t){.title = "All pages are saved", .line = "Read them without Wi-Fi", .tag = 1});
```

[A reminder at a time of day](../guides/cards-and-reminders.md#a-reminder-at-a-time-of-day) has one with `at`.

## os_notify_cancel

```c
void os_notify_cancel(uint16_t tag);
```

Takes back the notifications of this app with the tag, whether they wait or have come, or all of them with 0. What a [card](#os_card_t) said at its end stays.

## os_tone

```c
void os_tone(unsigned hz, unsigned ms);
```

Plays a sine tone and returns at once. A new tone replaces the last without a click. It mixes with music that plays, and stops when the app closes.

- `hz`: up to 20000, more is reduced to that. 0 stops the tone.
- `ms`: its length. 0 stops the tone.

The volume is the user's, and it may be 0. Show what you play as well.

## os_tilt_t

```c type
typedef struct {
    int16_t x, y, z;
} os_tilt_t;
```

Which way is down, in 1/1000 of gravity: `x` to the right, `y` down the screen, `z` into it. A device flat on a table gives 0, 0, 1000. Upright on its lower edge it gives 0, 1000, 0.

## os_tilt

```c
bool os_tilt(os_tilt_t *out);
```

Reads the motion sensor. The first call wakes it, and it sleeps again when the app closes.

**Returns** `false` when the sensor does not answer, and leaves `out` alone. On the device it answers only inside `key` and `draw`, not in `open` or `close`.

Readings shake by a few thousandths. Read every 33 ms or so and average, as [`apps/level`](../../apps/level/app.c) does.

## os_random

```c
uint32_t os_random(void);
```

Returns 32 random bits. Good for games. On the device they can be predicted, so do not make a password from them. In tests they are the same each time.

```c
int dice = 1 + (int)(os_random() % 6);
```
