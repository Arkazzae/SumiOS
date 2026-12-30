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

A side has at most 65,535 pixels. Files gives the decoders 46,408 bytes, and with that:

- A PNG needs the 32 KB history of deflate and one row before scaling. That leaves 8,832 bytes for a
  row: 2,208 pixels of RGBA or 2,944 of RGB with 8 bits, half of that with 16, 7,808 with a
  palette. A wider one is `PICTURE_LARGE`. The height does not matter.
- JPEG scales while it decodes, to 1/2, 1/4 or 1/8, so its size hardly matters. A progressive one
  that is wide may be sharpened only to 1/2 or 1/4 when it is zoomed.
  A baseline one opens at any width. A progressive one in colour opens up to about 50,000 pixels, and
  a wider one is `PICTURE_LARGE`. The tables that the components keep take 384 bytes of the same
  memory, about 540 pixels of that width.
- A JPEG with several scans can have up to 24. With more, what they give is shown and the result is
  `PICTURE_DAMAGED`. A segment of quantization tables has at most 1,032 bytes, twice what the four
  take, and one of Huffman codes 2,184, enough for all eight.
- No call reads the card for longer than a second, or a second more than the work it was given, at
  0.70 ms a sector. What needs more is `PICTURE_DAMAGED`. Sectors of the table of clusters count as
  well: a jump forwards costs one for each 512 KB, and a jump back as many as lie in front of the
  place. That holds for clusters of 4 KB in one piece. Smaller ones, or a file in many pieces, take
  longer than the decoders know. The longest opening of 8,656 pictures that come with macOS takes 8 ms.
- At most 100 empty IDAT chunks of a PNG in a row, and 512 fill bytes in front of a marker of a JPEG.

## How a picture comes

Each pixel of the screen is the mean of all pixels under it. Only interlaced PNG and GIF show the
nearest one, because their rows are out of order.

- A step ends soon after its work is done, also in the middle of a row, a scan or a chain of empty
  blocks. When a read fails the view ends as `PICTURE_LOST`, and the next one starts afresh. On the
  device an open file stays without a card once a read of it has failed, also when the card is back, so
  Files opens it again.
- A baseline JPEG over one megapixel shows its Exif thumbnail first, if it has one. The place of
  every few rows is remembered, so moving a zoomed picture does not start from the top.
- A progressive JPEG shows its first scan at 1/8, which is all a large one needs on this screen. With
  coarse tables of quantization the later bits are read as well, or the colours would be wrong.
  Closer views read all scans side by side, a row of blocks at a time, and keep no coefficients
  beyond that row.
- PNG and GIF are read from the start for every view, which is slow far down in a large one.
- BMP reads only the rows it needs, in the order of the file. Most have their last row first, so they
  appear from the bottom up. A jump far into a large one is spread over several steps.

## Tests

`tests/test_pictures.c` opens a file of every kind, compares the pixels with a formula, cuts the files
at many lengths, lets the card fail at every read and changes bytes at random. `tests/pictures_made.h` makes
the kinds that have no file, and files that would keep a decoder busy: every call has a limit for the
card and the processor there. `targets/s3/tests/test_pictures.c` runs the decoders on the card code of
the device and counts the sectors. More changed bytes:
`build/host/test_pictures <count> <seed>`. `tests/test_pictures_compare.py` compares with Pillow and
libjpeg and is skipped without Pillow. `tests/pictures/make.py` draws the files.
