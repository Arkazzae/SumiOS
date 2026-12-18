# Rendering

How SumiOS gets a smooth picture out of the Cardputer ADV. Figures marked † are calculated and still have to be measured on the device. All others about speed were measured on one, at 240 MHz.

## The problem

The panel has its own memory and refreshes itself from it about 59 times a second, one line every 49 µs. In landscape those lines are the 240 **columns** of the picture, so the refresh sweeps from left to right.

The usual landscape mode asks the controller to swap rows and columns and then sends the picture row by row, top to bottom. Every row crosses every column, so the refresh always catches a picture that is half old and half new. That is the tearing seen on this device, and no SPI speed fixes it: modelled over all possible start times, no full-screen update is clean at either 40 or 80 MHz†.

The panel's tearing-effect signal would normally help, but it is not connected on this board.

## The solution

**Send the picture column by column, in the direction of the refresh.** The controller stays in its native orientation and the software transposes. At 40 MHz, 91% of start times are then clean with no synchronisation at all†.

**Start each frame at the right moment.** The controller reports which line it is refreshing (command `45h`). One look before each frame, about 0.1 ms, tells how long to wait until the refresh is out of the way: not at all nine times out of ten, and never more than 2 ms. There is nothing to calibrate and nothing to drift. Only one picture is sent per refresh, since nobody could see a second one.

**Keep 40 MHz.** The panel is specified up to 62.5 MHz and the chip can only choose 40 or 80. A full frame takes 13.40 ms of the 16.81 ms between two refreshes, 13.06 ms of it on the wire.

**Send 136 rows, not 135.** The vector instructions work in blocks of 8 × 8 pixels, so every column gets one more pixel than the screen has. It lands in the part of the controller's memory that is never shown.

**Let the panel swap the bytes.** It is told to read the low byte of a pixel first, as the processor stores it, which removes work from every loop.

**Let the panel complete the colours.** It has 6 bits per channel and RGB565 has only 5 for red and blue. The panel fills the sixth with a copy of the highest, so white is fully white and greys have no tint. The setting this board usually runs with fills in a zero.

## Layers

| Layer | Format | Size | When |
| --- | --- | --- | --- |
| App | RGB565, 240 × 136 | 65,280 B | An app is in front |
| Background | 15 colours | 45 B | Home with something running |
| Picture | RGB565, 96 × 96 | 18,432 B | Home with a cover or a live card, app pages in the store |
| Small picture | RGB565, 34 × 34 | 2,312 B | The strip over an app |
| System | 4 bits per pixel, 240 × 135 | 16,200 B | Always |
| Transfer buffers | 3 × 16 columns of 136, RGB565 | 13,056 B | Always |

| On screen | Display memory |
| --- | --- |
| System screen | 29 KB |
| Home with a live card | 48 KB, 50 KB while the next card shows at the edge, 68 KB while two cards switch |
| App with the strip | 97 KB |
| App, with or without a dialog above it | 95 KB |

**The system layer holds one value per pixel: how much white.** Over black that gives the sixteen greys. Over a coloured background the same drawing becomes translucent white, so home needs no second version of itself.

**The background is computed, not stored.** Fifteen colours in a 5 × 3 grid are blended into a smooth surface while the frame is being sent, with ordered dithering to hide the steps of RGB565.

The layers are combined while a frame is being sent. For each group of 16 columns the streamer takes the app or the background, adds the picture, darkens the app if a dialog is open, replaces it with black inside the dialog's shape, blends the system layer, transposes and queues the result. One group takes 0.87 ms to send, which leaves about 95 processor cycles per pixel to prepare the next.

**Pictures.** Home has up to three: while cards switch, the one that goes, the one that comes and the next one at the edge. They never overlap more than two deep on a column. Each picture can be dimmed by itself, from 0 to 64, which is how a paused card darkens its picture without a second copy. A dimmed picture costs 45 instructions a pixel on the S3 instead of 28.

**One picture above the sheet.** The strip over an app needs its small picture on the dark sheet, not under it. The scene has one slot for that. When it is empty it costs one test per group of columns.

A system dialog therefore never touches the pixels of the app under it, and the app can keep moving. Over a system screen there is only one layer, so the dialog is drawn into it and the screen is drawn again when the dialog closes.

An app may also supply its own buffer with a palette. The streamer expands it on the way out, which suits emulators and games.

## Time budget

The app layer must not change while it is being sent. That leaves about 3.6 ms of drawing per frame at 60 frames per second.

| On the device, whole screen drawn again | Drawing | Combining the layers |
| --- | --- | --- |
| Home | 0.53 ms | 0.4 ms |
| Launcher, moving | 2.73 ms | 0.4 ms |
| Search | 1.10 ms | 0.4 ms |
| Settings | 1.63 ms | 0.4 ms |
| Dialog over an app | 3.57 ms, once | 1.7 ms |
| Strip over an app | 2.88 ms | 1.2 ms |
| Home with two cards and a computed background | 0.50 ms | 7.0 ms |

Layers are combined while the previous group is on the wire, so that work adds nothing to the 13.4 ms of a full frame as long as it stays below them. `python tests/device/bench/run.py <port>` repeats these measurements.

An app that needs longer runs at 30 frames per second or uses its own buffer.

## What is written in assembly

Everything exists in C first. Nothing has to be in assembly to be smooth, because 95 cycles per pixel are available. Assembly gives the time back to the app.

| Loop | In C | In assembly | Decision |
| --- | --- | --- | --- |
| Turning rows into columns | 3.3 cycles per pixel | 0.47 | Done. Every pixel of every frame goes through it: 0.07 ms per frame instead of 0.45 |
| White over black | 10 on a settings screen | 3.0 | Done, by the routine for white over colour, which gives the same sixteen greys: 0.41 ms per frame instead of 1.35. C keeps its table of greys |
| White over colour | 23 when nearly every pixel is covered | 3.2 | Done, on columns after the turn, so it works under every scene: 0.43 ms per frame instead of 3.13. A block of 8 x 8 without white costs eight loads |
| Expanding a palette | 6 | 2† | When an emulator needs it |
| Filling | 1.1 | 0.2† | When fills take up a measured frame |
| The computed background | 38 | 2 to 3† | First a better version in C |
| Glyphs | 1,100 per glyph on the white layer, 2,240 in colour | no gain, the runs are short† | Stays in C |
| Mixing audio | 10 per sample | 1.5 | Stays in C, it is 0.4% of one core |

White and dimming use weights in 1/64 and cut instead of rounding. That is what the vector unit can do in two multiplications, and the C version is defined to give the same result bit for bit.

## Rules

- Nothing is sent when nothing has changed.
- Only the changed range of columns is sent.
- Animations are functions of time, evaluated for the moment the frame will be visible. They never count frames.
- Drawing and streaming code runs from flash. Only the turn from rows into columns (`gfx_transpose`) and white over the layers below (`gfx_white`) are in internal RAM. While flash is erased nothing that runs from flash moves, so the picture stands still meanwhile: 16 ms for 4 KB, 43 ms for 64 KB ([architecture.md](architecture.md)).
- Every assembly routine has a C version with the same result, and a test that compares them.
- Loops read and write words through `gfx_word_t`. The SDK turns `memcpy` into a real call even for four bytes, which made filling ten times slower.

## To measure first

The first answers are in [hardware.md](hardware.md#10-measured-on-a-device): the line counter is readable and stable, the panel accepts the low byte first, and the extra row stays hidden behind the glass. Still open:

1. Is the picture free of tearing on a high-speed camera, compared with the usual landscape mode?
2. How much RAM is free with Wi-Fi, TLS and audio running together?
3. Are the sixteen greys evenly spaced to the eye, and does the backlight flicker when dimmed?

## If it does not work out

- Too little RAM: apps draw with a palette, 32,640 B instead of 65,280 B.
- Sending too slow: 12-bit colour takes 9.72 ms per frame.
