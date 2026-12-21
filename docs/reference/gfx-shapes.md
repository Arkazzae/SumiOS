# Shapes, pictures and icons

[`gfx/shape.h`](../../components/gfx/include/gfx/shape.h) and [`gfx/path.h`](../../components/gfx/include/gfx/path.h). Edges are smooth, and drawing outside the [clip](gfx-surface.md#gfx_surface_clip) has no effect. None of these functions fails or keeps a pointer after it returns.

Coordinates are whole pixels in `int`, and 1/256 of a pixel in [`gfx_fx_t`](gfx-surface.md#gfx_fx_t).

**Stack:** icons, polygons, lines, circles, arcs and numbers take up to 4.9 KB of the app's 12 KB while they draw. Do not call them deep inside your own functions with large local arrays.

## gfx_rect

```c
void gfx_rect(gfx_surface_t *s, int x, int y, int w, int h, gfx_ink_t ink);
```

Fills a rectangle of whole pixels. Nothing is drawn when `w` or `h` is 0 or less.

```c
gfx_rect(s, 0, 134, GFX_W * a->count / 100, 1, (gfx_ink_t){gfx_rgb(80, 220, 140), 255});
```

## gfx_round_t

```c type
typedef struct {
    gfx_fx_t x, y, w, h;
    gfx_fx_t radius;
} gfx_round_t;
```

A rectangle with rounded corners, in fractions of a pixel, so it can move by less than one.

## gfx_round

```c
void gfx_round(gfx_surface_t *s, const gfx_round_t *r, gfx_ink_t ink);
```

Fills a rounded rectangle. The corner is a continuous curve that starts 1.28 radii from the corner, not a quarter of a circle.

- `r->radius`: at most 128 px, and at most half the shorter side divided by 1.28. More is reduced to that. Below 0.3 px the corners are square.
- Nothing is drawn when `r->w` or `r->h` is 0 or less.

```c
gfx_round_t button = {GFX_FX(70), GFX_FX(100), GFX_FX(100), GFX_FX(26), GFX_FX(8)};
gfx_round(s, &button, (gfx_ink_t){0xFFFF, 255});
```

## gfx_image_t

```c type
typedef struct {
    const uint16_t *pixels;
    int16_t w, h;
    int16_t stride;
} gfx_image_t;
```

An RGB565 picture. `stride` counts **pixels** from one row to the next, unlike the stride of a surface, which counts bytes. It is `w` unless the picture is a part of a larger one.

## gfx_image

```c
void gfx_image(gfx_surface_t *s, const gfx_image_t *im, int x, int y, gfx_fx_t radius);
```

Copies a picture to the surface with its top left corner at `x`, `y`. There is no transparency and no scaling.

- `radius`: rounds the corners like [`gfx_round`](#gfx_round). 0 keeps them square.

On a `GFX_WHITE4` surface nothing is drawn.

```c
static const uint16_t checks[4] = {0xFFFF, 0, 0, 0xFFFF};
gfx_image(s, &(gfx_image_t){checks, 2, 2, 2}, 10, 10, 0);
```

## gfx_icon_t

```c type
typedef struct {
    const uint8_t *data;
} gfx_icon_t;
```

An outline in a square of 256 units. Each command is a byte with the operation in the top two bits and a count in the low six, then the coordinates, one byte each:

| Operation | Byte | Then |
| --- | --- | --- |
| `GFX_PATH_END` (0) | `0x00` | nothing, the icon ends |
| `GFX_PATH_MOVE` (1) | `0x41` | `x y`. A new contour starts, and the last one closes |
| `GFX_PATH_LINE` (2) | `0x80 + count` | `count` times `x y` |
| `GFX_PATH_QUAD` (3) | `0xC0 + count` | `count` times `cx cy x y`, the control point and the end |

The winding is non-zero, as in SVG: a contour that runs the other way inside another cuts a hole. An icon without `GFX_PATH_END` is read past its end.

The icons of the system, such as `gfx_icon_play` in `gfx/assets.h`, are not available to apps. A package that uses one is [refused](build-errors.md). [Icon and cover](../guides/icon-and-cover.md#draw-an-icon-inside-the-app) shows how to turn an SVG into these bytes.

## gfx_icon

```c
void gfx_icon(gfx_surface_t *s, const gfx_icon_t *icon, gfx_fx_t cx, gfx_fx_t cy, gfx_fx_t size, gfx_ink_t ink);
```

Draws an icon.

- `cx`, `cy`: where the middle of the 256-unit square goes.
- `size`: the side of the whole square. At 0 or less, or above 4096 px, nothing is drawn.

```c
static const uint8_t play[] = {0x41, 72, 48, 0x82, 208, 128, 72, 208, 0};
gfx_icon(s, &(gfx_icon_t){play}, GFX_FX(120), GFX_FX(67), GFX_FX(40), (gfx_ink_t){0xFFFF, 255});
```

## gfx_point_t

```c type
typedef struct {
    gfx_fx_t x, y;
} gfx_point_t;
```

## gfx_polygon

```c
void gfx_polygon(gfx_surface_t *s, const gfx_point_t *p, int n, gfx_ink_t ink);
```

Fills the shape with `n` corners. The last corner connects to the first. Nothing is drawn with fewer than 3.

```c
const gfx_point_t arrow[] = {{GFX_FX(110), GFX_FX(30)}, {GFX_FX(130), GFX_FX(30)},
                             {GFX_FX(120), GFX_FX(18)}};
gfx_polygon(s, arrow, 3, (gfx_ink_t){0xFFFF, 255});
```

## gfx_polyline

```c
void gfx_polyline(gfx_surface_t *s, const gfx_point_t *p, int n, gfx_fx_t width, gfx_ink_t ink);
```

Draws lines through `n` points, with round joints and ends. The ends reach `width` / 2 past the first and last point.

One point, or several in the same place, give a dot of that width. Nothing is drawn when `n` is less than 1 or `width` is 0 or less.

```c
const gfx_point_t tick[] = {{GFX_FX(100), GFX_FX(70)}, {GFX_FX(114), GFX_FX(84)},
                            {GFX_FX(142), GFX_FX(52)}};
gfx_polyline(s, tick, 3, GFX_FX(6), (gfx_ink_t){0xFFFF, 255});
```

## gfx_circle

```c
void gfx_circle(gfx_surface_t *s, gfx_fx_t cx, gfx_fx_t cy, gfx_fx_t r, gfx_ink_t ink);
```

Fills a circle around `cx`, `cy`. Nothing is drawn when `r` is 0 or less. For an outline use [`gfx_arc`](#gfx_arc) with a sweep of 65536.

## gfx_arc

```c
void gfx_arc(gfx_surface_t *s, gfx_fx_t cx, gfx_fx_t cy, gfx_fx_t r, gfx_fx_t width, int32_t start, int32_t sweep, gfx_ink_t ink);
```

Draws a part of a ring with round ends.

- `r`: to the middle of the stroke, so the ring reaches `r + width / 2` from the centre.
- `start`: where it begins, in 1/65536 of a turn clockwise from twelve o'clock. 16384 is three o'clock.
- `sweep`: how far it goes. A negative one goes anticlockwise. From 65536 on, either way, it is the whole ring without ends. 0 draws a dot of the stroke's width, so leave the call out for an empty gauge.

Nothing is drawn when `width` is 0 or less, or `r` is negative.

```c
gfx_arc(s, GFX_FX(120), GFX_FX(67), GFX_FX(54), GFX_FX(8), 0, a->count * 65536 / 60,
        (gfx_ink_t){gfx_rgb(80, 220, 140), 255});
```
