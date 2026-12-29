# Pictures

Opens JPEG, PNG, GIF and BMP for the [Files app](../../apps/files), straight from the card to a
screen of 240 x 135. [pictures.h](include/pictures/pictures.h) is the whole interface. The decoders
allocate nothing: the caller gives one block of memory and a function that reads a part of the file.
`picture_step` does a little work and returns, so keys and sound go on between the steps.

## What opens

| Format | Read | Not read |
| --- | --- | --- |
| JPEG | Baseline and progressive, 8 bits, grey or colour, sampling up to 4 x 4 in whole steps, restart markers, the orientation of Exif | CMYK, 12 bits, arithmetic coding, lossless |
| PNG | All colour types and depths, transparency, interlacing | |
| GIF | The first picture, also interlaced and transparent | The rest of an animation |
| BMP | 1 to 32 bits without compression, bit masks, both directions | Run lengths |

WebP and HEIC are recognised by their first bytes and refused as `PICTURE_FOREIGN`. Transparent
pixels lie on grey. Colour profiles are ignored. The checksums of PNG are not checked.

## Limits

A side has at most 65,535 pixels. Files gives the decoders 46,400 bytes, and with that:

- A PNG needs the 32 KB history of deflate and one row before scaling. That leaves 8,832 bytes for a
  row: 2,208 pixels of RGBA or 2,944 of RGB with 8 bits, half of that with 16, 7,808 with a
  palette. A wider one is `PICTURE_LARGE`. The height does not matter.
- JPEG scales while it decodes, to 1/2, 1/4 or 1/8, so its size hardly matters. A progressive one
  that is wide may be sharpened only to 1/2 or 1/4 when it is zoomed.
- A progressive JPEG can have up to 24 scans.

## How a picture comes

Each pixel of the screen is the mean of all pixels under it. Only interlaced PNG and GIF show the
nearest one, because their rows are out of order.

- A baseline JPEG over one megapixel shows its Exif thumbnail first, if it has one. The place of
  every few rows is remembered, so moving a zoomed picture does not start from the top.
- A progressive JPEG shows its first scan at 1/8, which is all a large one needs on this screen.
  Closer views read all scans side by side, a row of blocks at a time, and keep no coefficients
  beyond that row.
- PNG and GIF are read from the start for every view, which is slow far down in a large one.
- BMP reads only the rows it needs.

## Tests

`tests/test_pictures.c` opens a file of every kind, compares the pixels with a formula, cuts the files
at many lengths, lets the card fail and changes bytes at random. More of the last:
`build/host/test_pictures <count> <seed>`. `tests/test_pictures_compare.py` compares with Pillow and
libjpeg and is skipped without Pillow. `tests/pictures/make.py` draws the files.
