# Display probe

Does display.c put on the real panel what s3_panel_draw puts there, how long
does a picture take, and what happens when the DMA loses its clock? Everything
runs from RAM through the ROM download path. Nothing is written to flash, no
sound, no eFuse or lock bit, and a reset puts the chip back as it was.

    sh tests/device/display/build.sh      # two images
    python3 tests/device/display/run.py   # the same, plus the image check
    python3 tests/device/display/run.py PORT --expect-version V --expect-apps N
    python3 tests/device/display/results.py build/display_probe/last.log
    make build/host/test_s3_display_probe # the pass rule

`--strips-at 3fc8bc00` puts the four strips there instead of in the image, to
see whether the DMA reads that memory: the end of the range `low` has the
place of the product's strips, `3fcf3c00` the end of `high`. Both passed on
2026-12-22, with the times of the strips inside the image. That is GDMA reading:
nothing was written by DMA, and the data cache was idle.

`--fast` runs the same probe after the system's
[clock start](../../../targets/s3/clock.md): the CPU at 240 MHz, the DMA and
SPI2's registers at 80. The rule counts in microseconds and stays the same.
Run the [clock probe](../clock/README.md) first.

With a port the runner loads the image, prints the lines, keeps them in
`build/display_probe/last.log`, judges them, then resets the chip and checks
the installed system. The run takes a few seconds.

The panel shows four coloured corner blocks, then plain black, then a
coloured background with two pictures and white bars, sent again and again.

## Steps

1. The CPU clock of download mode, the panel's ID and MADCTL.
2. The sending time of 20 plain pictures by `s3_panel_draw`. Then the corner
   picture with it, five pixels read back with RAMRD.
3. The panel cleared, the same picture in strips, the same pixels read after
   `s3_display_stop`. They must be equal.
4. A block of 48 columns at column 96: read inside and outside both edges.
5. 400 readings of the scan line, and the lines gone by in 5 ms. `sweep.c`
   takes 48.9 us a line.
6. 60 pictures each with 2, 3 and 4 strips, plain and composed by
   `gfx_stream`, at every phase of the refresh. After each set, the interrupt
   bits SPI2 and the DMA channel were left with.
7. The DMA clock off and its reset on, as a careless other user would leave
   them: between two pictures, where the driver must carry on, and under a
   strip on the wire, where it must fail and then start again.
8. The CPU's way, last because it is for good: two such losses in a row, each
   followed by `s3_display_again`, then the corner picture with its pixels read
   back and the time of 20 plain pictures, window and strips.

A `way` line says whether the DMA or the CPU sends: after the first strip
picture, before the last step and whenever the driver changes.

A line that reports a failed picture is followed by a `fault` line: the
error, `SPI_DMA_INT_RAW` and the channel's `OUT_INT_RAW` as the driver found
them before its resets, and whether the transfer was still on the wire. The
loss under a strip always has one. They do not change the verdict.

## Passing

- Every pixel read after a strip picture equals the one after
  `s3_panel_draw`, and the block lands in its own columns.
- The scan line has no value outside 1 and 14 to 333 and moves at 46 to 52 us
  a line.
- No errors, a plain picture in 13 to 16 ms, `s3_display_window` within 250 us.
- Every `way` line up to the last step says DMA.
- In the last step each loss is `S3_DISPLAY_LOST` and `s3_display_again`
  starts again, by the CPU after the second. The pixels read back as before
  and a picture takes at least 26 ms, as the wire alone needs 26.1, and at most
  1.05 times `s3_panel_draw`'s of step 2, which has one row less and no window.
- The loss between pictures is survived, the one under a strip reports
  `S3_DISPLAY_LOST`, and the next picture is right.

The times of the composed scene are reported, not judged.

## What this does not tell

Without `--fast` the CPU runs at 40 MHz, so composing is about six times
slower than in the system, and a composed picture is slower than the wire. At
240 MHz composing takes 8.5 ms and the picture keeps the wire's 13.1 ms
(2026-12-22). Tearing is not measured: only a camera shows it. The CPU at 80
and 160 MHz is not tried; SPI2 runs from the crystal at all of them.
