# Rendering

How CardOS gets a smooth picture out of the Cardputer ADV. Figures marked † are calculated and still have to be measured on the device.

## The problem

The panel has its own memory and refreshes itself from it about 59 times a second, one line every 49 µs. In landscape those lines are the 240 **columns** of the picture, so the refresh sweeps from left to right.

The usual landscape mode asks the controller to swap rows and columns and then sends the picture row by row, top to bottom. Every row crosses every column, so the refresh always catches a picture that is half old and half new. That is the tearing seen on this device, and no SPI speed fixes it: modelled over all possible start times, no full-screen update is clean at either 40 or 80 MHz†.

The panel's tearing-effect signal would normally help, but it is not connected on this board.

## The solution

**Send the picture column by column, in the direction of the refresh.** The controller stays in its native orientation and the software transposes. At 40 MHz, 91% of start times are then clean with no synchronisation at all†.

**Start each frame at the right moment.** The controller reports which line it is refreshing (command `45h`). Reading it twice gives the period and phase, and a timer then starts each frame just behind the refresh. An occasional read corrects the drift.

**Keep 40 MHz.** The panel is specified up to 62.5 MHz and the chip can only choose 40 or 80. A full frame takes 12.96 ms of the 16.86 ms available.

## Layers

| Layer | Format | Size | Purpose |
| --- | --- | --- | --- |
| Base | RGB565, 240 × 135 | 64,800 B | The app in front, or a system screen |
| System overlay | 8-bit grey with transparency, up to 216 × 111 | 23,976 B | Dialogs, notifications, status bar |
| Transfer buffers | 3 × 16 columns, RGB565 | 12,960 B | Handed to the SPI DMA |

With lookup tables and bookkeeping, the display uses about 104 KB of RAM.

The layers are combined while a frame is being sent. For each group of 16 columns the streamer transposes the base, darkens it if a dialog is open, blends the overlay and queues the result. A system dialog therefore never touches the pixels of the app under it, and the app can keep moving.

An app may also supply its own buffer with a palette. The streamer expands it on the way out, which suits emulators and games.

## Time budget

The base layer must not change while it is being sent. That leaves about 3.7 ms of drawing per frame at 60 frames per second.

| System transition | Drawing† | Sending |
| --- | --- | --- |
| Launcher carousel | 0.65 ms | 7.2 ms, only the rows it covers |
| Icon growing into an app | 0.3 ms | 12.96 ms |
| Scrolling list | 0.4 ms | 12.96 ms |
| Fade to black | none | 12.96 ms, or none with the backlight |

An app that needs longer runs at 30 frames per second or uses its own buffer.

## Rules

- Nothing is sent when nothing has changed.
- Only the changed range of columns is sent.
- Animations are functions of time, evaluated for the moment the frame will be visible. They never count frames.
- Drawing and streaming code lives in internal RAM, so writing to flash does not stall the picture.
- Every assembly routine has a C version with the same result, and a test that compares them.

## To measure first

The design depends on the first two.

1. Is the line counter readable over the shared data line, and is it stable?
2. Is the picture free of tearing on a high-speed camera, compared with the usual landscape mode?
3. What do the transpose, blend and fill loops cost in cycles, in C and with the S3 vector instructions?
4. How much RAM is free with Wi-Fi, TLS and audio running together?
5. Are the sixteen greys evenly spaced to the eye, and does the backlight flicker when dimmed?

## If it does not work out

- Line counter unreadable: send column by column without synchronisation.
- Too little RAM: drop the overlay, draw dialogs into the base and have the app redraw when they close.
- Sending too slow: 12-bit colour takes 9.72 ms per frame.
