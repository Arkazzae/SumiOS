# Text and numbers

[`gfx/text.h`](../../components/gfx/include/gfx/text.h) and [`gfx/number.h`](../../components/gfx/include/gfx/number.h). Fonts come from [`os_font`](system.md#os_font).

Text is UTF-8 with its length in bytes, so a part of a longer text needs no copy. Fonts have ASCII, Latin-1, Latin Extended-A, `ȘșȚț`, the punctuation from `–` to `…`, `‹›`, `€`, the arrows `←↑→↓` and the minus `−`. Any other character, a line break included, is drawn as the font's replacement box.

## gfx_style_t

```c type
typedef struct {
    const gfx_font_t *font;
    gfx_align_t align;
    int8_t track;
    gfx_ink_t ink;
} gfx_style_t;
```

- `font`: from `os_font`. `NULL` crashes the app.
- `align`: what `x` is. `GFX_LEFT` (0) makes it the left end, `GFX_CENTER` (1) the middle and `GFX_RIGHT` (2) the right end.
- `track`: extra space after every character, in 1/16 px. Usually 0.
- `ink`: a [`gfx_ink_t`](gfx-surface.md#gfx_ink_t).

## gfx_text

```c
int gfx_text(gfx_surface_t *s, int x, int y, const char *text, size_t len, const gfx_style_t *style);
```

Draws one line of text.

- `x`: the end or the middle of the text, by `style->align`.
- `y`: the **baseline**, the line the letters stand on. Capitals of the 15 px font reach 11 px above it.
- `len`: in bytes.

**Returns** the width in pixels. There is no wrapping and no tab.

```c
const gfx_style_t style = {os_font(OS_FONT_15_BOLD), GFX_CENTER, 0, {0xFFFF, 255}};
gfx_text(s, GFX_W / 2, 72, "Ready", 5, &style);
```

## gfx_text_ellipsis

```c
int gfx_text_ellipsis(gfx_surface_t *s, int x, int y, const char *text, size_t len, int width, const gfx_style_t *style);
```

Draws like [`gfx_text`](#gfx_text), and ends with `…` when the text is wider than `width` pixels. Spaces before the `…` are left out. When not even the `…` fits, only that is drawn, and it is wider than `width`.

**Returns** the width of what was drawn.

## gfx_text_width

```c
int gfx_text_width(const gfx_font_t *font, const char *text, size_t len, int track);
```

Returns the width of a text in pixels, the same as `gfx_text` with this `track`.

## gfx_text_fit

```c
size_t gfx_text_fit(const gfx_font_t *font, const char *text, size_t len, int track, int width);
```

Returns how many bytes from the start of the text fit into `width` pixels. It never cuts a character in half, and it does not look for spaces. Break lines at words like this:

```c
const gfx_font_t *font = os_font(OS_FONT_14);
const gfx_style_t style = {font, GFX_LEFT, 0, {0xFFFF, 255}};
const char *text = "Longer than the screen is wide, so it goes on in the next line.";
size_t left = strlen(text);
for (int y = 24; left; y += 18) {
    size_t n = gfx_text_fit(font, text, left, 0, GFX_W - 24), cut = n;
    while (n < left && cut && text[cut] != ' ')
        cut--;
    n = cut ? cut : n ? n : 1;
    gfx_text(s, 12, y, text, n, &style);
    text += n;
    left -= n;
    for (; left && *text == ' '; left--)
        text++;
}
```

## gfx_utf8

```c
uint32_t gfx_utf8(const char **s, const char *end);
```

Reads one character of UTF-8 and moves `*s` past it.

**Returns** the code point. At `end` it returns 0 and leaves `*s` alone. For a byte that does not start a valid character it returns U+FFFD and moves one byte. A zero byte in the text also gives 0, but moves, so compare `*s` with `end` in a loop.

```c
const char *p = "zażółć", *end = p + strlen(p);
int characters = 0;
while (p < end) {
    gfx_utf8(&p, end);
    characters++; /* 6, while strlen gives 10. */
}
```

## gfx_number_style_t

```c type
typedef struct {
    gfx_fx_t size;
    gfx_align_t align;
    bool steady;
    gfx_ink_t ink;
} gfx_number_style_t;
```

- `size`: of the type, any size. Digits are 0.73 of it high: 53 px at `GFX_FX(72)`. Below about 28 px `gfx_text` is sharper.
- `steady`: gives all digits the same width, so a running number does not shake.

## gfx_number

```c
gfx_fx_t gfx_number(gfx_surface_t *s, gfx_fx_t x, gfx_fx_t y, const char *text, const gfx_number_style_t *style);
```

Draws a large number. `text` ends with a zero byte. `y` is the baseline, and digits have no part below it.

It draws digits, `.`, `,`, `:`, `+`, `-`, `−`, `°`, `E` and the space. A `-` is drawn as a minus. **Any other character is skipped**, so `12 km` comes out as `12`.

**Returns** the width in 1/256 px.

```c
char text[8];
snprintf(text, sizeof text, "%d:%02d", a->count / 60, a->count % 60);
const gfx_number_style_t style = {GFX_FX(72), GFX_CENTER, true, {0xFFFF, 255}};
gfx_number(s, GFX_FX(120), GFX_FX(94), text, &style);
```

## gfx_number_width

```c
gfx_fx_t gfx_number_width(const char *text, gfx_fx_t size, bool steady);
```

Returns the width in 1/256 px that `gfx_number` gives this text, and 0 when it holds nothing that can be drawn. Use it to put a unit next to the number.

```c
gfx_fx_t half = gfx_number_width("72", GFX_FX(60), false) / 2;
const gfx_style_t unit = {os_font(OS_FONT_15_BOLD), GFX_LEFT, 0, {0xFFFF, 255}};
gfx_text(s, 120 + (half >> 8) + 4, 90, "bpm", 3, &unit);
```
