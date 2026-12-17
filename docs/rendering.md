# Rendering

How CardOS gets a smooth picture out of the Cardputer ADV. Figures marked † are calculated and still have to be measured on the device.

## The problem

The panel has its own memory and refreshes itself from it about 59 times a second, one line every 49 µs. In landscape those lines are the 240 **columns** of the picture, so the refresh sweeps from left to right.

The usual landscape mode asks the controller to swap rows and columns and then sends the picture row by row, top to bottom. Every row crosses every column, so the refresh always catches a picture that is half old and half new. That is the tearing seen on this device, and no SPI speed fixes it: modelled over all possible start times, no full-screen update is clean at either 40 or 80 MHz†.

The panel's tearing-effect signal would normally help, but it is not connected on this board.

## The solution

**Send the picture column by column, in the direction of the refresh.** The controller stays in its native orientation and the software transposes. At 40 MHz, 91% of start times are then clean with no synchronisation at all†.

**Start each frame at the right moment.** The controller reports which line it is refreshing (command `45h`). Reading it twice gives the period and phase, and a timer then starts each frame just behind the refresh. An occasional read corrects the drift.

**Keep 40 MHz.** The panel is specified up to 62.5 MHz and the chip can only choose 40 or 80. A full frame takes 13.06 ms of the 16.86 ms available.

**Send 136 rows, not 135.** The vector instructions work in blocks of 8 × 8 pixels, so every column gets one more pixel than the screen has. It lands in the part of the controller's memory that is never shown.

**Let the panel swap the bytes.** It can be told to read the low byte of a pixel first, as the processor stores it, which removes work from every loop.

## Layers

| Layer | Format | Size | When |
| --- | --- | --- | --- |
| App | RGB565, 240 × 136 | 65,280 B | An app is in front |
| Background | 15 colours | 45 B | Home with something running |
| Picture | RGB565, 96 × 96 | 18,432 B | Home with a cover or a live card, app pages in the store |
| System | 4 bits per pixel, 240 × 135 | 16,200 B | Always |
| Transfer buffers | 3 × 16 columns of 136, RGB565 | 13,056 B | Always |

| On screen | Display memory |
| --- | --- |
| System screen | 29 KB |
| Home with a live card | 48 KB, 50 KB while the next card shows at the edge |
| App, with or without a dialog above it | 95 KB |

**The system layer holds one value per pixel: how much white.** Over black that gives the sixteen greys. Over a coloured background the same drawing becomes translucent white, so home needs no second version of itself.

**The background is computed, not stored.** Fifteen colours in a 5 × 3 grid are blended into a smooth surface while the frame is being sent, with ordered dithering to hide the steps of RGB565.

The layers are combined while a frame is being sent. For each group of 16 columns the streamer takes the app or the background, adds the picture, darkens the app if a dialog is open, replaces it with black inside the dialog's shape, blends the system layer, transposes and queues the result. One group takes 0.87 ms to send, which leaves about 95 processor cycles per pixel to prepare the next†.

A system dialog therefore never touches the pixels of the app under it, and the app can keep moving. Over a system screen there is only one layer, so the dialog is drawn into it and the screen is drawn again when the dialog closes.

An app may also supply its own buffer with a palette. The streamer expands it on the way out, which suits emulators and games.

## Time budget

The app layer must not change while it is being sent. That leaves about 3.6 ms of drawing per frame at 60 frames per second.

| System transition | Drawing† | Sending |
| --- | --- | --- |
| Launcher carousel | 0.65 ms | 7.2 ms, only the rows it covers |
| Icon growing into an app | 0.3 ms | 13.06 ms |
| Scrolling list | 0.4 ms | 13.06 ms |
| Fade to black | none | 13.06 ms, or none with the backlight |

An app that needs longer runs at 30 frames per second or uses its own buffer.

## What is written in assembly

Everything exists in C first. The worst pixel, with an app, a dialog and dimming, costs about 45 cycles in C out of the 95 available†, so nothing has to be in assembly to be smooth. Assembly gives the time back to the app.

| Loop | In C† | In assembly† | Decision |
| --- | --- | --- | --- |
| Turning rows into columns | 4 to 7 cycles per pixel | 0.75 | Now. Every pixel of every frame goes through it |
| White over colour | 20 to 25 | 3.4 | After it has been measured |
| Expanding a palette | 7 to 9 | 2 | When an emulator needs it |
| Filling | 0.5 to 1 | 0.2 | When fills take up a measured frame |
| The computed background | 12 to 24 | 2 to 3 | Stays in C |
| Glyphs and edges | 8 to 10 | no gain, the runs are short | Stays in C |
| Mixing audio | 10 per sample | 1.5 | Stays in C, it is 0.4% of one core |

White and dimming use weights in 1/64 and cut instead of rounding. That is what the vector unit can do in two multiplications, and the C version is defined to give the same result bit for bit.

## Rules

- Nothing is sent when nothing has changed.
- Only the changed range of columns is sent.
- Animations are functions of time, evaluated for the moment the frame will be visible. They never count frames.
- Drawing and streaming code lives in internal RAM, so writing to flash does not stall the picture.
- Every assembly routine has a C version with the same result, and a test that compares them.

## To measure first

The design depends on the first two.

1. Is the line counter readable over the shared data line, and is it stable? Does the panel accept the low byte first, and does the extra row stay hidden?
2. Is the picture free of tearing on a high-speed camera, compared with the usual landscape mode?
3. What do the background, transpose, blend and fill loops cost in cycles, in C and with the S3 vector instructions?
4. How much RAM is free with Wi-Fi, TLS and audio running together?
5. Are the sixteen greys evenly spaced to the eye, and does the backlight flicker when dimmed?

## If it does not work out

- Line counter unreadable: send column by column without synchronisation.
- Too little RAM: apps draw with a palette, 32,640 B instead of 65,280 B.
- Sending too slow: 12-bit colour takes 9.72 ms per frame.
