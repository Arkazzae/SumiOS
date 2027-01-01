# The app

<!-- frame
typedef struct { int count; int64_t started; } state_t;
-->

[`sumios/app.h`](../../sdk/include/sumios/app.h). An app is one constant table. The system calls its functions one after another, never two at once.

## os_app_t

```c type
typedef struct {
    uint32_t api;
    uint32_t memory;
    void (*open)(void *app, int64_t now);
    void (*close)(void *app);
    bool (*key)(void *app, const os_key_t *key, int64_t now);
    int64_t (*draw)(void *app, gfx_surface_t *s, int64_t now);
} os_app_t;
```

The table is a constant called `app_` and the id of the app, with `_` for each `-`: `my-app` has `app_my_app`. All four functions are required. A `NULL` crashes the app.

An app can have more tables, with any names. It starts with this one and goes on as another with [`os_become`](#os_become).

- `api`: `SUMIOS_API` (4), the interface you build for. The package builder refuses any other number, and the device starts no other.
- `memory`: how many bytes the app needs for everything that changes, usually `sizeof` one structure. At most `OS_MEMORY_MAX` (49152). The system clears it before `open`, passes it as `app` to every function, and takes it back after `close`. A large app writes `OS_LARGE` here, see [os_memory](#os_memory).

`now` counts microseconds. It never jumps, and it starts again when the device restarts, so do not save it. For the time of day there is [`os_time`](system.md#os_time).

```c
#include "sumios.h"

typedef struct {
    bool on;
} lamp_t;

static void open(void *app, int64_t now)
{
    (void)app, (void)now;
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    lamp_t *l = app;
    (void)now;
    if (key->code != ' ')
        return false;
    l->on ^= key->kind == OS_PRESS;
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    const lamp_t *l = app;
    (void)now;
    gfx_clear(s, l->on ? 0xFFFF : 0);
    return OS_NEVER;
}

const os_app_t app_lamp = {SUMIOS_API, sizeof(lamp_t), open, close, key, draw};
```

## open

Called once, before the first picture. Load saved values here. `draw` follows at once.

## key

Called for each press, repeat and release. Return `true` if the app used the key.

When it returns `false` for a press of Esc, the system closes the app. An app with several screens uses Esc to go back one, and returns `false` on the first.

The system draws after every key, used or not. What a key looks like is in [Keys](key.md).

## draw

Called when it is time for a picture. `now` is the moment the picture will be seen, one refresh of the panel (16.8 ms) ahead.

- The surface is 240 × 136 pixels in RGB565, black when the app opens. The last row is never visible.
- While the device is locked with a PIN, `draw` is not called. It is again after the PIN, with the pixels as they were. A card that ends meanwhile rings by itself.
- The pixels from the last `draw` are still there. Draw only what changed, or start with `gfx_clear`.

**Returns** when to draw next: `now` for the next frame, a later moment, or `OS_NEVER` for after the next key. The panel shows 59.5 frames per second, so nothing is drawn more often. The device takes a moment in the past as the next frame. In the simulator and in tests it stops the app with `draw() asked for a time in the past`.

A timer that changes once a second:

```c
int64_t second = (now - a->started) / 1000000;
return a->started + (second + 1) * 1000000;
```

## close

Called when the app is left: by Esc, by G0, or by a switch to another app. Save what has to be there next time. Everything the app opened is closed after it: files, the tone, the motion sensor, a request on its way. Music from [`os_play`](play.md) and the card from [`os_card`](system.md#os_card) stay.

An app that stops answering or crashes does not get `close`. Save important changes when they happen.

## os_memory

```c
void *os_memory(size_t *size);
```

The block of a large app: an app that needs more than `OS_MEMORY_MAX`, such as a big game. It asks with `OS_LARGE(state, block)` in place of `memory`, for example `OS_LARGE(sizeof(game_t), 160 * 1024)`:

- `state` is what every function gets as `app`. At most `OS_STATE_MAX` (8192) bytes.
- `block` is what `os_memory` gives. From `OS_BLOCK_MIN` (32768) to `OS_BLOCK_MAX` (204800) bytes, in steps of 1024. Anything smaller fits into the memory of an ordinary app.

Both are full of zeros before `open` and gone after `close`.

**Returns** the block, the same one from `open` to `close`, and writes its size to `size`, at least what the app asked for. In an app that is not large it returns `NULL` and writes 0. `size` can be `NULL`.

The block is the memory that the player, the network and the services use in other apps. So while a large app is open:

| Function | Answer |
| --- | --- |
| [`os_play`](play.md#os_play), [`os_play_compact`](play.md#os_play_compact), [`os_playing`](play.md#os_playing), [`os_play_album`](play.md#os_play_album) | `false`. Music stops when the app opens and does not come back by itself |
| [`os_http`](http.md#os_http), [`os_request`](connect.md#os_request) | `OS_OFFLINE` |
| [`os_weather_read`](weather.md#os_weather_read) after a request | `OS_WEATHER_OFFLINE` |

[`os_notes`](devices.md#os_notes), [`os_tone`](system.md#os_tone), files and saved values work as always.

What an app only reads does not have to be in memory: [flash](flash.md) takes hundreds of KB, in any app.

[A large game](../guides/save-data.md#a-large-game) shows one, and what to save. An app that needs the network first and the block after that has [two tables](#os_become).

## os_become

```c
bool os_become(const os_app_t *next);
```

Goes on as another table of the same app, without the home screen in between. An app cannot have the network and a [block](#os_memory) at once, but it can have one after the other. An ordinary table loads a page to the microSD card. A large one takes the block and works on the page. Then the ordinary one is back, and online.

```c
#include <string.h>

#include "sumios.h"

typedef struct {
    const char *says;
} load_t;

typedef struct {
    int step;
} work_t;

static const char FILE_NAME[] = "/viewer/page.tmp";
const os_app_t app_viewer;
static const os_app_t large;

static void load_open(void *app, int64_t now)
{
    load_t *l = app;
    (void)now;
    os_became_t how = os_became();
    if (how == OS_BECAME_NOTHING)
        os_remove(FILE_NAME); /* G0 or a restart can have left it. */
    l->says = how == OS_BECAME_THIS ? "Done" : how == OS_BECAME_BACK ? "No memory for it" : "Enter: load";
}

static bool load_key(void *app, const os_key_t *key, int64_t now)
{
    load_t *l = app;
    (void)now;
    if (key->code != OS_KEY_ENTER || key->kind != OS_PRESS)
        return false;
    /* Here the page comes with os_http, piece by piece, and its file is closed. */
    l->says = os_become(&large) ? "One moment" : "Not now";
    return true;
}

static int64_t load_draw(void *app, gfx_surface_t *s, int64_t now)
{
    const load_t *l = app;
    (void)now;
    const gfx_style_t style = {os_font(OS_FONT_15), GFX_LEFT, 0, {0xFFFF, 255}};
    gfx_clear(s, 0);
    gfx_text(s, 12, 72, l->says, strlen(l->says), &style);
    return OS_NEVER;
}

static void work_open(void *app, int64_t now)
{
    (void)app, (void)now;
}

static bool work_key(void *app, const os_key_t *key, int64_t now)
{
    (void)app, (void)key, (void)now;
    return false;
}

static int64_t work_draw(void *app, gfx_surface_t *s, int64_t now)
{
    work_t *w = app;
    (void)s; /* What the other table drew stays on the screen. */
    /* Here a piece of the work in every picture, with os_memory() and the file. */
    if (++w->step == 10)
        os_become(&app_viewer);
    return now;
}

static void none(void *app)
{
    (void)app;
}

const os_app_t app_viewer = {SUMIOS_API, sizeof(load_t), load_open, none, load_key, load_draw};
static const os_app_t large = {SUMIOS_API, OS_LARGE(sizeof(work_t), 160 * 1024), work_open, none, work_key, work_draw};
```

Call it in `key` or `draw`. It only notes the wish, and your function goes on to its end. What `draw` puts on the screen in the same call is still shown.

**Returns** `true` when the app changes. Then nothing of this table is called any more but `close`, and after that `next` opens as any app does: its memory is full of zeros, the surface is black, typing is off. What the app opened has been closed, as after every `close`. The last picture stays until `next` draws, so draw first what you would like to be there.

It returns `false`, and nothing happens, when

- `next` is not a table among the constants of this app, or asks for too much memory. A table that the app puts together in its own memory is none
- the app has asked already. The first call counts
- the call comes from `open` or `close`
- `next` is large and the [Portal](../portal.md) is on. The system says so to the user, as for music

A change to an ordinary table takes no time. A large one can wait for its memory for up to a second. Meanwhile no key reaches the app. Esc gives the change up, and the table that asked opens again. G0 goes home, as always. When the memory does not come, the table that asked opens again too, and [`os_became`](#os_became) tells it. If that one is large itself and gets none either, the app ends.

For everything else the app stays open. It is not asked again about its [hosts](app-json.md#network) or the account, and its notifications go on.

**What to take along.** Memory does not go over, but [`os_become_with`](#os_become_with) takes up to 4 KB and the open temporary files along. What has to outlive the app as well goes to the card, in an ordinary file with a name of your own, closed before you ask. An unfinished [`os_write`](files.md#os_write) is dropped, and with plain `os_become` a [temporary file](files.md#os_open) is gone with the table that opened it. So is, always, [data in flash](flash.md), but the same data is there again quickly. Delete a file that you no longer need, and look for an old one when the app starts. A few bytes can go into [`os_save`](system.md#os_save), but not at every change: that wears the flash.

**The network.** It stops for the block and does not start again by itself. The next [`os_http`](http.md#os_http) starts it and is `OS_PENDING` until there is an answer, which takes a second or two longer than one that finds the network there. So load everything you need before you change, not one file at a time.

## os_become_with

```c
bool os_become_with(const os_app_t *next, const void *kept, size_t size);
```

As [`os_become`](#os_become), and `next` can read the `size` bytes at `kept` with [`os_kept`](#os_kept), up to `OS_KEPT_MAX`, 4,096. Files from `os_open("", OS_TEMP)` stay open and the pointers to them stay good, so put them into what you keep. All other files and folders are closed. An open file counts against the four of the app until somebody closes it.

```c
typedef struct {
    os_file_t *page;
    int row;
} kept_t;

static bool work_on(os_file_t *page, int row, const os_app_t *next)
{
    kept_t k = {.page = page, .row = row};
    return os_become_with(next, &k, sizeof k);
}
```

**Returns** `false` also when `size` is 0 or too large. Then the table goes on as it was.

The bytes are in memory only, never in flash or on the card. A restart, G0 and the end of the app clear them, and so does the one who reads them. So a password or a cookie can be among them.

## os_kept

```c
size_t os_kept(void *out, size_t room);
```

Copies what the table before has kept to `out`. Ask in `open`: it works once, and the next change clears what nobody has read.

**Returns** how many bytes that are, or 0 when there is nothing or `room` is too small. A table that is back with `OS_BECAME_BACK` gets what it kept itself, with its files, so it can go on as if nothing had happened.

## os_became

```c
os_became_t os_became(void);
```

**Returns** how the open table was opened. It is the same from `open` to `close`.

```c type
typedef enum {
    OS_BECAME_NOTHING,
    OS_BECAME_THIS,
    OS_BECAME_BACK,
} os_became_t;
```

| Value | The table |
| --- | --- |
| `OS_BECAME_NOTHING` | was opened as always, from the home screen or from another app |
| `OS_BECAME_THIS` | was asked for with `os_become` |
| `OS_BECAME_BACK` | asked for the other one, which got no memory or which the user did not wait for. It started anew, so do not ask again at once |

## Time and stack

All apps run in the same loop as the system. While one of your functions runs, nothing else does: no key is handled, G0 included, and the screen does not change. After 15 s in one function the device restarts, says which app stopped, and what was not saved is lost. Reading a large file counts as progress, for up to 2 minutes. Split long work into pieces, and do one in each `draw`.

The stack has 12 KB and is shared with the system, so keep larger arrays in the app's memory.

## os_frame_acquire

```c
void os_frame_acquire(void);
```

A large app can let the display finish reading the preceding picture while it prepares the next one. After the first call, call this function before reading or writing any surface pixels in every subsequent `draw`, including menus and errors. The call waits for pending display and scaling work. The simulator draws synchronously.

A turn spent entirely on computation can return without acquiring the surface. The device can then keep the last picture on the display. Keys still reach the app between turns.

## os_frame_ready

```c
bool os_frame_ready(void);
```

Check before starting a picture. Returns false when the previous display transfer is likely to block the producer. With line scaling, the queue can accept work shortly before that transfer ends. This is a timing estimate. A large app can then skip rendering and use its turn for simulation or input. This check never waits. It returns true on a synchronous display. You still need [os_frame_acquire](#os_frame_acquire) before accessing the pixels.

## os_frame_bgr555

```c
bool os_frame_bgr555(unsigned y, const uint16_t *line);
```

After opting in with [os_frame_acquire](#os_frame_acquire), a large app can submit a 240 × 160 picture one line at a time. Pass 240 pixels in BGR555 order, red in bits 0 through 4 and bit 15 clear. Start at `y = 0` and finish at `y = 159`. A successful call copies the input before returning, so the app can reuse its line buffer immediately.

The second CPU scales the picture with bilinear interpolation into columns 19 through 220 and rows 0 through 134. Acquire the frame again before touching the pixels. If your app only streams lines, return from `draw` directly. The system finishes scaling before presentation and can omit unchanged side panels. If the first call returns false, draw the picture in software. If the second CPU fails mid-picture, abandon that picture and use the software path on the next turn.

## No global variables

A variable outside a function has to be `const`. The package builder refuses an app with any other, `static` ones inside functions included. There is no `malloc`. Put everything that changes into the app's memory. The simulator accepts globals, so the first sign of one is the [build error](build-errors.md).

## OS_NEVER

```c type
#define OS_NEVER INT64_MAX
```

What `draw` returns when nothing moves.
