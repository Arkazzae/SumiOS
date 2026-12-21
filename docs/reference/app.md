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

- `api`: `SUMIOS_API` (4), the interface you build for. The package builder refuses any other number. The release system runs packages for interfaces 1 to 4, the native build only 4.
- `memory`: how many bytes the app needs for everything that changes, usually `sizeof` one structure. At most `OS_MEMORY_MAX` (49152). The system clears it before `open`, passes it as `app` to every function, and takes it back after `close`.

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
- The pixels from the last `draw` are still there. Draw only what changed, or start with `gfx_clear`.

**Returns** when to draw next: `now` for the next frame, a later moment, or `OS_NEVER` for after the next key. The panel shows 59.5 frames per second, so nothing is drawn more often. The release system takes a moment in the past as the next frame. In the simulator and in tests it stops the app with `draw() asked for a time in the past`.

A timer that changes once a second:

```c
int64_t second = (now - a->started) / 1000000;
return a->started + (second + 1) * 1000000;
```

## close

Called when the app is left: by Esc, by G0, or by a switch to another app. Save what has to be there next time. Everything the app opened is closed after it: files, the tone, the motion sensor, a request on its way. Music from [`os_play`](play.md) and the card from [`os_card`](system.md#os_card) stay.

An app that stops answering or crashes does not get `close`. Save important changes when they happen.

## Time and stack

| Function | May take | Then |
| --- | --- | --- |
| `open`, `key`, `draw` | 3 s | A dialog offers to wait or to close the app |
| `close` | 1 s | The same |

Keys wait while a function runs, up to 8 of them. Split long work into pieces, and do one in each `draw`.

On the native build all apps run in the same loop as the system. A function that does not return stops the whole device there.

The stack has 12 KB. Drawing takes up to 5 KB of it, so keep larger arrays in the app's memory.

## No global variables

A variable outside a function has to be `const`. The package builder refuses an app with any other, `static` ones inside functions included. There is no `malloc`. Put everything that changes into the app's memory. The simulator accepts globals, so the first sign of one is the [build error](build-errors.md).

## OS_NEVER

```c type
#define OS_NEVER INT64_MAX
```

What `draw` returns when nothing moves.
