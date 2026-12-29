# Brand files

| File | Use |
| --- | --- |
| `wordmark-white.svg`, `wordmark-black.svg` | The logo. White on black or black on white, nothing else |
| `banner.webp` | Moving header, 1280 × 400 |
| `banner.png` | The same header standing still, for people who turn animations off |
| `social-preview.png` | Picture shown with links, 1280 × 640 |
| `cardputer.webp`, `cardputer.png` | The device with the system on it, moving and standing still |
| `apps.webp`, `apps.png` | Five apps on the device, moving and standing still |
| `screens/`, `apps/` | Pictures from `tests/screens/` and the apps' tests, drawn by the firmware's own code, at three times their size |
| `icons/` | The system icons, made by [`tools/icons/draw.py`](../tools/icons/draw.py) |

**The rule:** the name is black and white, like the system. In the header the letter O borrows its colours from the apps, because that is where colour comes from. Do not tint the whole name, add a symbol or set it in another typeface.

The screens are enlarged by a whole number without smoothing, so every square is one pixel of the panel.

## The device

The device is drawn in Blender from [M5Stack's model of the case](https://github.com/m5stack/M5_Hardware/blob/d99c537a05aebb07eb4d28d6e3c3ac8d35b8b271/Products/K132-Adv_Cardputer-Adv/Structures/Cardputer-Adv.stl), © 2021 M5Stack, under the [MIT licence](https://github.com/m5stack/M5_Hardware/blob/master/LICENSE). The keys' signs, the stickers, the screws and the display are made by [`tools/render/cardputer.py`](../tools/render/cardputer.py), with the stickers traced from M5Stack's photos. They are set in [Montserrat](https://github.com/JulietaUla/Montserrat) and [Barlow](https://github.com/jpt/barlow), under the SIL Open Font License.

What is on its screen is a recording of the real shell and apps, made on a computer. [`tools/render/reel.py`](../tools/render/reel.py) presses the keys and tilts the motion sensor, and the device in the picture does the same.

You need Blender 5.2, the model, the static `.ttf` files of both typefaces in one folder (Montserrat Regular, SemiBold and Bold, Barlow Regular, Medium, SemiBold and Bold), Pillow, and `webpmux` from libwebp. The paths below are examples.

```sh
python3 tools/render/reel.py system build/reel      # or: apps
blender -b --factory-startup -P tools/render/cardputer.py -- --model Cardputer-Adv.stl \
    --fonts fonts --reel build/reel --out build/frames --width 1200 --height 750 --samples 48  # apps: 1120 by 800
python3 tools/render/reel.py webp build/reel build/frames brand/cardputer.webp
python3 tools/render/reel.py pictures brand         # brand/screens and brand/apps
```

For one picture give `--screen picture.png --out device.png` in place of `--reel`, with a screen of 240 × 135. `--view` turns it: `hero`, `front`, `stamp`, `flat` or `back`.

## Icons

![System icons, white on black](icons.png)

The launcher test draws each tile in Classic, Color (dark) and Color (light) with the same renderer as the display.

![Launcher icons in all three styles](../tests/screens/launcher-icons.png)

Everything else about the look is in [docs/design.md](../docs/design.md).
