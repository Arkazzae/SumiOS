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

[A large game](../guides/save-data.md#a-large-game) shows one, and what to save.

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
