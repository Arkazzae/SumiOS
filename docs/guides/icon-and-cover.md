# Icon and cover

## An app's icon

The Classic launcher draws the icon in black on white when the app is selected and in grey otherwise. Search always uses this outline. The two colour styles use [artwork in the firmware](../design.md) when it is available for the app ID. Set it in [`app.json`](../reference/app-json.md) with `"icon": "icon.svg"`. Without one the tile is empty.

The builder reads the first `<path d="…">` of the SVG and nothing else: no `fill` and no `transform`. It refuses a second path. The path has to follow four rules:

- A square of 256 units. Every coordinate is a whole number from 0 to 255.
- Only `M`, `L`, `Q` and `Z`, in capitals. The builder refuses any other letter.
- Solid shapes, no strokes. A line is a thin rectangle.
- A hole runs the other way round than the shape it is in.

### Draw it with the system's own shapes

The icons of the system come from [`draw.py`](../../tools/icons/draw.py): circles, rings, lines and rounded rectangles in a square of 32 units. It keeps all four rules for you. A stopwatch, from the SumiOS folder:

```sh check
PYTHONPATH=tools/icons python3 - > ../tally/icon.svg <<'END'
from draw import *
print(svg(solid(circle(16, 18, 11), box(13, 2, 19, 5)) + cut(circle(16, 18, 7.5)) +
          solid(line((16, 18), (16, 13)))), end="")
END
head -c 60 ../tally/icon.svg
```

```text
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256
```

`solid` adds shapes and `cut` makes holes. The first 180 lines of the file have all shapes, and its icons are examples to start from. Keep lines and gaps at 3 units or more, or they vanish at 17 px. Open the SVG in a browser to look at it.

If you draw in another program, combine everything into one path, then rewrite curves of the kind `C` as `Q` or short lines and round the numbers.

## Draw an icon inside the app

[`gfx_icon`](../reference/gfx-shapes.md#gfx_icon) needs the same path as bytes. This prints them:

```sh check
python3 - brand/icons/play.svg <<'END'
import re, sys
sys.path.insert(0, "tools/icons")
from pack import pack
path = re.search(r'd="([^"]+)"', open(sys.argv[1]).read()).group(1)
print("static const uint8_t play_icon[] = {" + ", ".join(map(str, pack(path))) + "};")
END
```

```text
static const uint8_t play_icon[] = {65, …, 0};
```

Paste the line into `app.c` and draw it at any size and in any colour. This is a triangle, white, 40 px, in the middle of the screen:

```c
static const uint8_t triangle[] = {65, 80, 50, 130, 210, 128, 80, 206, 0};
gfx_icon(s, &(gfx_icon_t){triangle}, GFX_FX(120), GFX_FX(68), GFX_FX(40), (gfx_ink_t){0xFFFF, 255});
```

## A game's cover

Use `"group": "games"` for a native game or `"group": "emulators"` for a console emulator. Games share a tile from the second game on. The first emulator gets the Emulators tile. Both screens show the selected cover at the top and small covers in a row below. An app without a cover shows its icon on grey. Add `"cover": "cover.png"` to `app.json`:

- 240 × 135 pixels, PNG, without transparency and not interlaced
- at most 16 colours
- the subject at the top and the right. The name lies over the bottom left, on a darker ground, and only the top 100 rows show behind it

The small one, 57 × 32, is made from the same picture. A cover takes about 20 KB of the package.

To cut any picture of 240 × 135 down to 16 colours you need [Pillow](https://pypi.org/project/pillow/):

```sh
python3 -c "from PIL import Image; Image.open('big.png').convert('RGB').quantize(16).save('cover.png')"
```

[Snake](../../apps/snake/cover.png) and [Fishing](../../apps/fishing/cover.png) are examples.
