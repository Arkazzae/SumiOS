# Draw and animate

Three rules give smooth pictures: compute positions from `now`, draw only what changed, and stop when nothing moves.

## Move something

A ball that crosses the screen in two seconds and comes back. Press Space to stop it.

```c
#include "sumios.h"

enum { CROSSING = 2000000, R = 12 }; /* Microseconds, pixels. */

typedef struct {
    bool moving;
    int64_t started, stopped; /* On the clock of `now`. */
} ball_t;

static void open(void *app, int64_t now)
{
    ball_t *b = app;
    b->moving = true;
    b->started = now;
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    ball_t *b = app;
    if (key->code != ' ')
        return false;
    if (key->kind == OS_PRESS) {
        if (b->moving)
            b->stopped = now;
        else
            b->started += now - b->stopped; /* Go on from the same place. */
        b->moving = !b->moving;
    }
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    const ball_t *b = app;
    int64_t t = ((b->moving ? now : b->stopped) - b->started) % (2 * CROSSING);
    if (t > CROSSING)
        t = 2 * CROSSING - t;
    gfx_fx_t x = GFX_FX(R) + (gfx_fx_t)(GFX_FX(GFX_W - 2 * R) * t / CROSSING);

    gfx_clear(s, gfx_rgb(20, 24, 40));
    gfx_circle(s, x, GFX_FX(68), GFX_FX(R), (gfx_ink_t){gfx_rgb(250, 190, 60), 255});
    return b->moving ? now : OS_NEVER;
}

const os_app_t app_ball = {SUMIOS_API, sizeof(ball_t), open, close, key, draw};
```

- The place comes from the time, not from `x += 2` in each frame. The ball keeps its speed when a frame is late.
- Positions are [`gfx_fx_t`](../reference/gfx-surface.md#gfx_fx_t), in 1/256 of a pixel. With whole pixels slow movement jerks.
- `return now` asks for the next frame. `return OS_NEVER` lets the device rest until the next key.

To slow down towards the end, bend the time before you use it. With `t` from 0 to 1, `1 - (1 - t) * (1 - t)` starts fast and stops gently.

## Draw only what changed

The surface keeps the last picture, and only the columns you touch go to the screen. A change in a small part does not need [`gfx_clear`](../reference/gfx-surface.md#gfx_clear).

[Metronome](../../apps/metronome/app.c) lights one field of the bar per beat. It limits drawing to that field, then draws the whole face through it, so the text on top stays right:

<!-- frame
typedef struct { int count; int beat; } state_t;
static void face(gfx_surface_t *s, const state_t *a, uint16_t back, uint16_t ink) { }
-->

```c
static void field(gfx_surface_t *s, const state_t *a, int beat, int beats, uint16_t back,
                  uint16_t ink)
{
    int x = GFX_W * beat / beats;
    gfx_surface_clip(
        s, &(gfx_rect_t){(int16_t)x, 0, (int16_t)(GFX_W * (beat + 1) / beats - x), GFX_ROWS});
    face(s, a, back, ink);
    gfx_surface_clip(s, NULL);
}
```

Then `draw` calls it twice: for the field that goes dark and for the one that lights up.

If you write into `s->pixels` yourself, tell the system which columns changed with [`gfx_surface_dirty`](../reference/gfx-surface.md#gfx_surface_dirty). The drawing functions do it for you.

## See what it costs

In the [simulator](test-an-app.md#look-closely-in-the-simulator), tick **Tint what changed**. Pixels with a new colour turn red: that is the part worth drawing. Pixels you draw again in the same colour stay as they are there, but the device still sends their columns.

A full screen takes 13.4 ms to send, out of 16.8 ms between two pictures of the panel. The numbers for each kind of drawing are in [Rendering](../rendering.md).

## Text that has to fit

Names come in all lengths. [`gfx_text_ellipsis`](../reference/gfx-text.md#gfx_text_ellipsis) cuts one with `…`:

```c
const char *name = "A very long name of a song that nobody shortened";
gfx_style_t style = {os_font(OS_FONT_15_BOLD), GFX_LEFT, 0, {0xFFFF, 255}};
gfx_text_ellipsis(s, 12, 25, name, strlen(name), GFX_W - 24, &style);
```

To choose sizes, colours and places that fit the system, see [Design](../design.md).
