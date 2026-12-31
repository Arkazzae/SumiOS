# Pictures in column strips

`display.c` sends the picture in the direction of the panel's refresh, from
strips of at most 16 columns, by DMA. A screen composed with `gfx_stream`
then needs two strips of 4,352 bytes in place of a 65,280 byte frame buffer,
and the CPU composes one while the other is on the wire. The method is the
one in [rendering](../../docs/rendering.md). Every image but the rescue shows
its pictures this way, through [show.c](show.c) with two strips.

## Use

    s3_panel_init();
    s3_display_start(memory, 2);      /* column order, 40 MHz */

    strip = s3_display_strip();       /* compose the first strip */
    while ((us = s3_display_window(x, columns)) > 0) ...
    s3_display_send(n);
    for each more strip: s3_display_strip(), compose, s3_display_send(n)
    while (s3_display_poll()) ...     /* or go on; the next call moves it */

    s3_display_stop();                /* row order, s3_panel_draw works */

`memory` is internal, 16-byte aligned and holds 2 to 4 strips. The driver
keeps 128 bytes of its own. Between start and stop only the calls of
`display.h` may use the panel. `s3_panel_probe` and `s3_panel_madctl` are
allowed between pictures, never from `s3_display_window` to the last strip:
they raise CS. Between pictures the memory of the strips is free, which the
[screenshot](shot.h) and the [live screen](mirror.h) use. `s3_show_lend` gives
it out.

There are no interrupts. A queued strip starts at the next call of
`s3_display_send`, `_strip`, `_window` or `_poll`. No call waits for the wire
or the refresh, except [without the DMA](#without-the-dma). `s3_display_window` takes 153 us in the model, nearly all of
it two bit-banged readings of the scan line, as the panel answers with the
line of the last asking. [The probe](../../tests/device/display/README.md)
reports the real time. Start and stop wait for at most one transfer limit a
strip.

## Keeping ahead of the refresh

`sweep.c` counts on 56 us a column; the wire takes 54.4. A picture that is
slower can be caught by the next refresh.

- Compose the first strip before `s3_display_window`. The margin for a late
  start is three lines, about 147 us.
- Use two strips unless you poll while composing. With two, the caller waits
  in `s3_display_strip` for the wire and starts the next strip at once. With
  three or four, a transfer can end while the caller composes, and the queued
  strip waits for it: call `s3_display_poll` in between.
- A strip that takes longer to compose than to send (0.87 ms) makes the
  picture slower than the wire, with any number of strips.

The driver does not limit itself to one picture a refresh. The caller paces.

## Clocks

SPI2 takes the 40 MHz crystal undivided (`SPI_CLK_EQU_SYSCLK`,
`SPI_MST_CLK_SEL` 0), so the wire does not depend on the CPU clock: 80, 160,
240 MHz and download mode are the same. 40 MHz is the limit in
[hardware](../../docs/hardware.md). Stop puts back the 20 MHz of `panel.c`.
Time limits are counted in CPU cycles with the clock found at startup.

## DMA

GDMA channel 1. Channel 0 is `i2s.c`'s and is not touched. A strip is one
SPI transfer of two descriptors, as one holds at most 4,095 bytes, and it
starts only when the strip is complete. SPI2 is started after the DMA has put
data in its FIFO.

The DMA clock and reset bits are shared with sound and the vault engines. The
driver only turns the clock on and the reset off, never resets the whole DMA
and leaves both as they are at stop. The others do the same. If the bits go off
under a running display all the same:

- between transfers, the next one sets the channel up again;
- under a transfer, the driver fails with `S3_DISPLAY_LOST`, as it cannot
  tell what arrived.

## Without the DMA

The same strips can go through SPI2's own FIFO, sent by the CPU in bursts of
64 bytes. The driver takes this way when the DMA does not:

- `s3_display_start` finds that channel 1 did not take its setup, or
- two pictures in a row fail by DMA. A picture that went out whole in between
  ends the row.

It stays on it until the system starts again, over stop and start too.
`s3_display_by_cpu` says which way is in use. The caller's loop:

    draw;
    while (s3_display_failed()) {
        if (!s3_display_again()) give up;
        draw the whole picture again;
    }

That is at most three pictures. `s3_display_again` starts with the same memory
and strips and keeps the bits `s3_display_fault` gives, for printing after a
change. A failure by the CPU is final: it returns false.

By the CPU the wire runs at 20 MHz, as `s3_panel_draw` has it, in place of
40 MHz by DMA. A strip is sent whole inside the call that would start it, so
calls do wait for the wire, about 1.8 ms a strip. A picture can tear: at this
speed the refresh overtakes it whatever the start, so
`s3_display_window` does not read the scan line and never asks to wait.
No register of the DMA is touched.

QEMU (esp-develop 9.2.2) reads SPI2, the DMA and the DMA's clock bit as zero,
so there the driver takes this way at once. The emulator therefore does not
cover the DMA path at all.

The system says which way feeds the panel. After the first picture it writes
`@display-dma` or `@display-cpu` to the UART, and again when the way changes,
then with the two words of `s3_display_fault`. The [runner](run.py) for a
board fails on `@display-cpu`. The [emulator's](boot/emulator/run.py) expects it.

## Failure

A transfer that does not end in 10 ms, a DMA error, SPI2 running out of data,
a missing end of transfer or a command that does not finish stops both ends,
resets SPI2 and channel 1 and sets `s3_display_failed` until the next
`s3_display_start` or `s3_display_again`. `s3_display_error` says which. `memory` is not read after
that. The panel stays in column order until stop or start.

## The other CPU

While a large app is open CPU1 sends the end of each picture ([send.c](send.c)).
CPU0 calls `s3_display_lend` between two strips, with those that are queued. CPU1
calls `s3_display_take` first, as the limit of the strip on the wire counts the
cycles of the CPU that calls. A failure on CPU1 only stops the queue. The resets
write registers that the sound's driver writes too, so `s3_display_back` does them.

## Tests

    make build/host/test_s3_display        # the driver and show.c on a model board
    make build/host/test_s3_display_probe  # the device probe's pass rule

[The model](tests/display_model.h) has the two shared SYSTEM bits, the pads,
SPI2, channel 1 and a panel with its own memory and refresh. The DMA reads
the strip while time passes, so writing into a strip on the wire changes the
picture. The pictures are compared with those of `gfx_stream` and
`s3_panel_draw`. It can also refuse the channel's setup, or read zero like
QEMU.

The model is written from the ESP-IDF v5.5 headers and the existing drivers.
It does not show that the registers behave so on the chip.
[The probe](../../tests/device/display/README.md) has to run on a device.
Unknown until then: that 40 MHz from the crystal reaches the glass, that
the FIFO and interrupt bits behave as described, the time of the scan-line
reading and the alignment of its answer. Tearing needs a camera.
