# Fonts

`make.py` turns the original font files into the C data in `components/gfx/assets/`. The font files themselves are not in the repository.

```sh
python3 tools/font/make.py InterVariable.ttf /usr/local/share/fonts/macfonts/SFMono/SF-Mono-Medium.otf
```

It needs Python 3.9 or newer and Pillow. The data in the repository was made with Pillow 11.3 and FreeType 2.13.3. Another FreeType can change single pixels.

## Where to get the fonts

- **Inter 4.001**, the variable font `InterVariable.ttf` from release 4.1 on [github.com/rsms/inter](https://github.com/rsms/inter/releases/tag/v4.1), under the SIL Open Font License 1.1 (see [`LICENSES/`](../../LICENSES/)).
- **SF Mono Medium**, the static OpenType font from macOS at `/usr/local/share/fonts/macfonts/SFMono/SF-Mono-Medium.otf` on the build machine. It supplies the terminal monospace face with Cyrillic; distribute it only where the macOS font licence allows.

## What it makes

| File | Font | Characters |
| --- | --- | --- |
| `font_inter_<size>_<weight>.c` | Inter at the sizes of the type scale in `docs/design.md` | Latin, see below |
| `font_clock_44.c`, `font_clock_62.c` | Inter 600 | Digits, colon, space, percent |
| `font_words_29.c` | Inter 600, for the time in words | Lower case Latin and Cyrillic |
| `font_mono_13.c` | SF Mono Medium, 8 px per character | Latin and Cyrillic |
| `latin.c` | The table of code points shared by the Latin fonts | |

`digits.py` makes `digits.c`, the outlines of the digits behind `gfx_number`, for numbers of any size. It reads the same Inter file and needs fontTools instead of Pillow:

```sh
python3 tools/font/digits.py InterVariable.ttf
```

Latin and Cyrillic include printable ASCII, Latin-1, Latin Extended-A, the Romanian letters with a comma below, basic Cyrillic (А–я, Ёё), dashes, typographic quotes, bullet, ellipsis, euro, numero sign, minus and four arrows: 449 characters and a replacement box. The tool checks that Polish, Czech, Hungarian, Turkish, Romanian and Russian are complete. Characters a font does not have, and all others, are drawn as the box.

Glyphs are rendered the way the design kit renders text: whole-pixel positions, hinted whole-pixel advances and no kerning. Weight and optical size are set as in the kit, optical size equal to the size below 30 px and 32 from there. The format is described in `components/gfx/include/gfx/font.h`.

Running the tool twice gives identical files.
