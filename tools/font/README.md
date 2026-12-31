# Fonts

`make.py` turns the original font files into the C data in `components/gfx/assets/`. The font files themselves are not in the repository.

```sh
python3 tools/font/make.py Inter.ttf AtkinsonHyperlegibleMono.ttf JetBrainsMono.ttf
```

It needs Python 3.9 or newer and Pillow. The data in the repository was made with Pillow 11.3 and FreeType 2.13.3. Another FreeType can change single pixels.

## Where to get the fonts

- **Inter 4.001**, the variable font `Inter[opsz,wght].ttf` from [Google Fonts](https://github.com/google/fonts/tree/main/ofl/inter). The `InterVariable.ttf` of the release on [github.com/rsms/inter](https://github.com/rsms/inter/releases/tag/v4.1) has the same version and other pixels.
- **Atkinson Hyperlegible Mono 2.001**, the variable font from [github.com/googlefonts/atkinson-hyperlegible-next-mono](https://github.com/googlefonts/atkinson-hyperlegible-next-mono) or Google Fonts.

- **JetBrains Mono 2.304**, the variable font `JetBrainsMono[wght].ttf` from [release 2.304](https://github.com/JetBrains/JetBrainsMono/releases/tag/v2.304). The terminal takes from it what Atkinson Hyperlegible Mono lacks: Cyrillic, the arrows and some Latin letters.

All are under the SIL Open Font License 1.1. The licences are in [`LICENSES/`](../../LICENSES/).

## What it makes

| File | Font | Characters |
| --- | --- | --- |
| `font_inter_<size>_<weight>.c` | Inter at the sizes of the type scale in `docs/design.md` | Latin and Cyrillic, see below |
| `font_clock_44.c`, `font_clock_62.c` | Inter 600 | Digits, colon, space, percent |
| `font_words_29.c` | Inter 600, for the time in words | Lower case Latin and Cyrillic |
| `font_mono_13.c` | Atkinson Hyperlegible Mono 500 and JetBrains Mono 500, 8 px per character | Latin and Cyrillic |
| `latin.c` | The table of code points shared by the text fonts | |

`digits.py` makes `digits.c`, the outlines of the digits behind `gfx_number`, for numbers of any size. It reads the same Inter file and needs fontTools instead of Pillow:

```sh
python3 tools/font/digits.py Inter.ttf
```

`web.py` cuts the same Inter file down to the two fonts of the Portal in `components/portal/web/fonts/`, one for Latin and one for Cyrillic. It needs fontTools with brotli. A character that a new text of the Portal uses may have to be added to its lists:

```sh
python3 tools/font/web.py Inter.ttf
```

Latin is printable ASCII, Latin-1, Latin Extended-A, the Romanian letters with a comma below, dashes, typographic quotes, bullet, ellipsis, euro, minus and four arrows: 341 characters. Cyrillic is U+0400 to U+045F, Ґ, ґ and №: 99 characters. A replacement box comes on top. The tool checks that Polish, Czech, Hungarian, Turkish, Romanian, Russian, Ukrainian and Belarusian are complete. Characters a font does not have, and all others, are drawn as the box.

Glyphs are rendered the way the design kit renders text: whole-pixel positions, hinted whole-pixel advances and no kerning. Weight and optical size are set as in the kit, optical size equal to the size below 30 px and 32 from there. The format is described in `components/gfx/include/gfx/font.h`.

Running the tool twice gives identical files.
