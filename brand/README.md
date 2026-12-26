# Brand files

| File | Use |
| --- | --- |
| `wordmark-white.svg`, `wordmark-black.svg` | The logo. White on black or black on white, nothing else |
| `banner.webp` | Moving header, 1280 × 400 |
| `banner.png` | The same header standing still, for people who turn animations off |
| `social-preview.png` | Picture shown with links, 1280 × 640 |
| `demo.webp` | The tour in the README: the screen at three times its size, with the keys that were pressed |
| `apps/` | App screens at twice their size |
| `screens/` | Pictures from `tests/screens/`, drawn by the firmware's own code, at three times their size |
| `icons/` | The system icons, made by [`tools/icons/draw.py`](../tools/icons/draw.py) |

**The rule:** the name is black and white, like the system. In the header the letter O borrows its colours from the apps, because that is where colour comes from. Do not tint the whole name, add a symbol or set it in another typeface.

The app screens and the tour are design pictures at the device's real resolution. They are enlarged by whole numbers without smoothing, so every square is one pixel of the panel.

![System icons, white on black](icons.png)

The launcher test draws each tile in Classic, Color (dark) and Color (light) with the same renderer as the display.

![Launcher icons in all three styles](../tests/screens/launcher-icons.png)

Everything else about the look is in [docs/design.md](../docs/design.md).
