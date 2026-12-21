# Surface and colour

<!-- frame
typedef struct { int count; uint16_t tile[48 * 48]; } state_t;
-->

[`gfx/types.h`](../../components/gfx/include/gfx/types.h), [`gfx/color.h`](../../components/gfx/include/gfx/color.h) and [`gfx/surface.h`](../../components/gfx/include/gfx/surface.h). `sumios.h` includes them.

An app draws on one surface, the `s` that `draw` gets: 240 × 136 pixels in RGB565, `GFX_W` (240) by `GFX_ROWS` (136). `GFX_H` (135) rows are visible. x grows to the right and y downwards, from the top left corner.

## gfx_fx_t

```c type
typedef int32_t gfx_fx_t;
#define GFX_FX(v) ((gfx_fx_t)((v) * 256))
```

A coordinate in 1/256 of a pixel. `GFX_FX` makes one from a whole number or a fraction. Shapes from [`gfx/path.h`](gfx-shapes.md) and [`gfx_number`](gfx-text.md#gfx_number) take these, everything else takes whole pixels.

A whole coordinate is the edge between two pixels. The pixel in column 10 reaches from `GFX_FX(10)` to `GFX_FX(11)`, and its middle is `GFX_FX(10.5)`. The middle of the visible screen is `GFX_FX(120)`, `GFX_FX(67.5)`.

## gfx_rect_t

```c type
typedef struct {
    int16_t x, y, w, h;
} gfx_rect_t;
```

A rectangle in whole pixels. It is empty when `w` or `h` is 0 or less.

## gfx_surface_t

```c type
typedef struct {
    void *pixels;
    int16_t w, h;
    uint16_t stride;
    gfx_format_t format;
    gfx_rect_t clip;
    int16_t dirty_x0, dirty_x1;
} gfx_surface_t;
```

- `pixels`, `w`, `h`: the memory and its size.
- `stride`: bytes from one row to the next. Rows of an app's surface have no gap.
- `format`: how a pixel is stored. `GFX_RGB565` is 16 bits in native byte order, the format of the app's surface. `GFX_WHITE4` is a level of white from 0 to 15, two pixels in a byte, for a surface of your own.
- `clip`: drawing outside this rectangle has no effect. Change it with [`gfx_surface_clip`](#gfx_surface_clip).
- `dirty_x0`, `dirty_x1`: the columns drawn on in this `draw`, `dirty_x1` not included. The system sends only these to the panel.

Before each `draw` the system resets the clip and the dirty columns, and leaves the pixels as they were.

To write pixels yourself, mark the columns afterwards:

```c
uint16_t *pixels = s->pixels;
for (int y = 0; y < GFX_H; y++)
    pixels[y * GFX_W + 100] = gfx_rgb(255, 0, 0);
gfx_surface_dirty(s, 100, 101);
```

## gfx_ink_t

```c type
typedef struct {
    uint16_t value;
    uint8_t alpha;
} gfx_ink_t;
```

What to draw with. `value` is a pixel from `gfx_rgb` on an RGB565 surface and a level from 0 to 15 on a `GFX_WHITE4` one. `alpha` is 255 for solid and 0 for nothing.

```c
gfx_ink_t shade = {gfx_rgb(0, 0, 0), 128}; /* Darkens what is below by half. */
gfx_rect(s, 0, 100, GFX_W, 35, shade);
```

## gfx_rgb

```c
uint16_t gfx_rgb(uint8_t r, uint8_t g, uint8_t b);
```

Returns the RGB565 pixel nearest to a colour with 8 bits per channel. When `r`, `g` and `b` are equal the result has no green or pink tint.

It is a call into the system, so work a colour out once and not for each pixel. It cannot fill a `static const`, which needs the number itself, such as `0xFFFF` for white.

## gfx_grey

```c
uint16_t gfx_grey(uint8_t level);
```

Returns the RGB565 grey for a level from 0, black, to 15, white. Only the low four bits of `level` count, so 16 is black again.

## gfx_mix565

```c
static inline uint16_t gfx_mix565(uint16_t a, uint16_t b, uint8_t t)
```

Returns a colour between two RGB565 pixels: `a` at `t` 0, `b` at 255. There are 33 steps between them.

```c
uint16_t cold = gfx_rgb(40, 90, 220), hot = gfx_rgb(240, 80, 30);
gfx_clear(s, gfx_mix565(cold, hot, (uint8_t)(a->count % 256)));
```

## gfx_scale565

```c
static inline uint16_t gfx_scale565(uint16_t p, unsigned w)
```

Returns the pixel darkened to `w`/64 of its brightness, with `w` from 0 to 64. Each channel is rounded down.

## gfx_white565

```c
static inline uint16_t gfx_white565(uint16_t p, unsigned level)
```

Returns the pixel with a level of white from 0 to 15 laid over it. The system draws its own screens over an app this way.

## gfx_white_weight

```c
static inline unsigned gfx_white_weight(unsigned level)
```

Returns how much a level of white from 0 to 15 covers in `gfx_white565`, in 1/64.

## gfx_div255

```c
static inline unsigned gfx_div255(unsigned v)
```

Returns `v / 255` without a division. It is exact for `v` below 65535.

## gfx_clear

```c
void gfx_clear(gfx_surface_t *s, uint16_t value);
```

Fills the clip with one pixel value. After `draw` begins the clip is the whole surface, so this clears the screen.

## gfx_surface_clip

```c
void gfx_surface_clip(gfx_surface_t *s, const gfx_rect_t *r);
```

Limits drawing to a rectangle until the next call or the end of `draw`.

- `r`: the rectangle. The part outside the surface is cut off. `NULL` means the whole surface again.

A new clip replaces the last one. They do not intersect.

```c
gfx_surface_clip(s, &(gfx_rect_t){0, 24, GFX_W, GFX_H - 24}); /* The list, under a title. */
gfx_clear(s, 0);
gfx_surface_clip(s, NULL);
```

## gfx_surface_dirty

```c
void gfx_surface_dirty(gfx_surface_t *s, int x0, int x1);
```

Marks columns `x0` to `x1`, `x1` not included, as changed. Call it after writing to `s->pixels`. The functions of gfx do it themselves.

Columns outside the surface are ignored. A change that is not marked appears on the panel only once something else touches the column. **Interface 3** and later.

## gfx_surface_clean

```c
void gfx_surface_clean(gfx_surface_t *s);
```

Marks no column as changed. The system does this before `draw`, so an app needs it only for a surface of its own.

## gfx_surface_init

```c
void gfx_surface_init(gfx_surface_t *s, void *pixels, int w, int h, gfx_format_t format);
```

Prepares a surface in your own memory, for a picture that is drawn once and copied often. The clip is the whole surface and every column is dirty. The pixels are left as they are.

- `pixels`: at least `h * GFX_STRIDE_RGB565(w)` bytes, or `h * GFX_STRIDE_WHITE4(w)`. The memory stays yours. Align it to 2 bytes for RGB565.

```c
gfx_surface_t own; /* a->tile is uint16_t[48 * 48] in the app's memory, 4,608 bytes. */
gfx_surface_init(&own, a->tile, 48, 48, GFX_RGB565);
gfx_clear(&own, 0);
gfx_circle(&own, GFX_FX(24), GFX_FX(24), GFX_FX(20), (gfx_ink_t){0xFFFF, 255});
gfx_image(s, &(gfx_image_t){a->tile, 48, 48, 48}, 96, 40, 0);
```

## gfx_blend_row

```c
void gfx_blend_row(gfx_surface_t *s, int x, int y, int n, const uint8_t *cover, gfx_ink_t ink);
```

Blends `n` pixels of row `y`, starting at `x`. Every shape and letter ends here, and so can a shape of your own.

- `cover`: `n` bytes, one for each pixel, from 0 for untouched to 255 for the full ink. `NULL` means 255 everywhere.
- `ink`: its alpha is multiplied with `cover`.

Pixels outside the clip are skipped, and the columns are marked as changed.
