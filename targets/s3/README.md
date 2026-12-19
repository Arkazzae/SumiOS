# SumiOS in ESP32-S3 RAM

This target runs on a Cardputer ADV through its USB Serial/JTAG ROM loader.
It reuses the SumiOS graphics renderer, Inter fonts, icons, vector fill and an instrumented version of the
[RAM entry](../../tests/device/bare_ram/start.S). It runs a polling loop on
one core with interrupts masked. There is no cold boot path, scheduler, heap,
persistent storage, networking or custom exception handling.

For an isolated ROM-to-desktop test with an independent fallback, see
[cold boot in QEMU](boot/README.md). That test uses temporary virtual disks
and requires no connected device.

## Build and preview

Put the Xtensa GCC 15.2 S3 wrapper, a native C compiler and Python 3.11+ with
esptool 5.7 on PATH. The target uses GCC headers and compiler arithmetic
helpers from libgcc. It links its own memory primitives. The host build
extracts the Inter 17 glyphs for the five app labels from the existing
font asset. The fonts for editable text remain complete.

```sh
unset IDF_PATH
sh targets/s3/build.sh
python targets/s3/run.py
```

Without a port the check stays offline. The twelve diagnostic frames
cover all five carousel selections, all five views, the enlarged QR
code and the return to the original selection. The native executable runs the same
navigation sequence and writes little-endian RGB565 frames. See the PNGs in
`build/s3`. Each device checksum covers all 64,800 bytes of a framebuffer.
Matching CRC32 values check the source pixels. The loader also checks three
pixels in display RAM. Neither test checks the visible image or physical
keys. The build runs the native [QR tests](app.md) and offline loader tests
for memory layout, allowed ROM commands, telemetry and reset on error.

## Temporary run

Close serial monitors and use a board that already boots SumiOS from slot A.
Replace PORT with the USB serial device. Set the expected version and count
to match the installation. These checks happen after reset.

```sh
python targets/s3/run.py PORT --expect-version 0.1.0-alpha.6 --expect-apps 17
```

For two minutes of interactive use starting directly on the launcher, run
this instead. The demo checks the first frame and skips the diagnostic tour.
Both commands default to the version and count above.

```sh
python targets/s3/run.py PORT --demo --hold 120
```

The runner takes the shared device lock and requires ESP32-S3 ROM. It sends
two checked segments using MEM_BEGIN and MEM_DATA, then MEM_END with the
entry address. It reports elapsed host time from MEM_END to the ready packet
(including USB scheduling, excluding the download and peripheral setup),
panel readback, keyboard configuration status, frame checksums and cycle
counts for rendering and SPI writes. No typed content is sent. The automatic
sequence runs before input polling. The hold interval is in seconds, default
2, maximum 300. Keep G0 released during reset.

The runner attempts a hard reset in `finally` through the open port and checks
slot, version and app count from the normal boot log. It issues no storage
commands. The host must stay connected. If USB stops responding, release G0,
reconnect the device and check the normal boot before another run. The
following command requests ROM identification and a hard reset only.

```sh
python targets/s3/run.py PORT --restore-only
```

## Memory and controls

Code occupies a 64 KiB window at 0x40380000 with data alias 0x3fc90000.
The 128 KiB data window starts at 0x3fca0000 and ends before 0x3fcc0000.
It holds constants, zeroed BSS including the framebuffer, a checked 64-byte
guard and a 12 KiB downward-growing stack. See `ram.map` for current usage.
The startup uses the ROM windowed ABI context and checks for a 40 MHz crystal
with divider one. The loop accumulates unsigned cycle differences at 40,000
cycles per millisecond, carrying fractional milliseconds across polls.

QR Codes starts in the centre of the carousel. The [keyboard](keys.md)
arrows move one place with wraparound. Enter opens the selection. G0 returns
home. Esc backs out one level. The [QR app](app.md) uses the SumiOS app
headers and runs the original editor and encoder with volatile records.
Use Fn with arrows while typing. Notes keeps up to 512 ASCII characters
in RAM. Enter inserts a line break and Backspace removes a character.

Timer accepts minutes and seconds as four digits. Enter starts or pauses
either timer. R restores the countdown duration or clears the stopwatch.
Both run in the background. The stopwatch wraps at 100 minutes. System shows the
[panel](panel.md) configuration readback and keyboard initialization result.

## Historical Cardputer ADV measurements

These results cover the three-tile build at `b4aab42`. The five-app
carousel, Timer and Notes have only been tested offline.

Three runs of the diagnostic image with the same 40 MHz clock produced
these timings. The host starts timing just before MEM_END. The first
instruction in the RAM image reads CCOUNT. The first-frame marker follows
the first completed SPI image transfer and includes peripheral setup.

| Run | Host ready, ms | Host first frame, ms | Entry to first frame, cycles |
| --- | ---: | ---: | ---: |
| 1 | 2.857 | 292.896 | 11702588 |
| 2 | 2.834 | 292.877 | 11702588 |
| 3 | 2.863 | 292.923 | 11702588 |

The median host time to the first frame was 292.896 ms. This excludes the
ROM download and measures a RAM launch only. The image used 25,740 bytes
of code, 30,132 bytes of constants and data, and 95,136 bytes of zeroed or
reserved memory including the guard and stack.

| Frame | CRC32 | Render cycles |
| --- | --- | ---: |
| Home | 0f842c17 | 498916 |
| Stopwatch | 2eadabb3 | 171878 |
| QR selected | fb06964a | 498916 |
| QR editor | efd2ad3c | 166026 |
| Enlarged QR | 17e590aa | 75604 |
| System | 0eb77f82 | 209753 |
| Home again | 0f842c17 | 498916 |

The diagnostic sends SUMIOS through the QR key handler, saves the record,
enlarges the code and clears the test session before interactive use.
Rendering excludes key handling and encoding. Each full SPI transfer took
1,262,081 cycles. Panel ID was 8181b3, MADCTL was 6c and keyboard setup
passed. RAMRD returned fcfcfc, 000000 and fcfcfc at (0,0), (68,15) and
(73,20) on the enlarged code.

The first two runs verified the installed system after reset. After the
third run the USB port remained visible but stopped returning boot data.
These measurements used a loader that re-entered ROM before resetting.
The current loader requests a single hard reset on the existing connection.
After reconnection the operator saw SumiOS on the display. The port was
unavailable for another version and app count check. The single-reset path
has been tested against a simulated ROM. The separate demo image has only
been checked offline.
