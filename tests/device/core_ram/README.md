# S3 clear and resampling comparison

Build and validate the RAM image offline with the [native tools](../../../targets/s3/README.md).
The [QEMU suite](../../../targets/s3/boot/README.md) runs the same comparison
and checks all 22 timing rows. Emulated cycle counts are useful only to
check the report format.

```sh
python3 -BS tests/device/core_ram/run.py
make test-s3
```

For a physical measurement, close the serial monitor, install pyserial on Windows and
run `python3 tests/device/core_ram/run.py PORT` with the USB Serial/JTAG port
of a Cardputer ADV running SumiOS in slot A. The optional `--expect-version`
and `--expect-apps` check the installed version and count after reset.
Use `--expect-native` for the native desktop. The shared [ROM transport](../../../targets/s3/rom.py)
loads the two segments, resets once after the test and checks the installed
boot log. It sends no flash commands and the test leaves the panel and codec
alone. The USB test leaves the ROM's 40 MHz clock unchanged.

A compiles the portable C paths with the same target flags as B, which uses PIE stores
and MAC16. The test checks every byte of the affected surfaces, including untouched
nibbles, guard regions and dirty columns. It varies clip widths, offsets and row counts.
The 128 KiB RAM build replays identical seeds to compare large surfaces in
16 KiB slices. The timed paths still clear the original full region.
For nine sample rates it compares random input in chunks, checking consumed and produced
counts, output with guards and the complete filter state. Offsets in the output log
are bytes for surfaces and samples for rate conversion.

## Cardputer ADV RAM run at 40 MHz

The native image completed all 22 checks in about 9 seconds. Early runs
lost the USB connection near 8 seconds. Feeding the ROM watchdogs at
progress markers allowed the full run and verification of the installed
system after reset. Selected medians in CPU cycles follow.

| Case | Calls per batch | A | B |
|---|---:|---:|---:|
| RGB565 240 × 136 | 1 | 26377 | 4169 |
| RGB565 240 × 135, offset 2 | 1 | 28479 | 4151 |
| WHITE4 240 × 135 | 1 | 37785 | 1113 |
| 48 kHz, 256 outputs | 4 | 99843 | 91274 |
| 48 kHz, 1024 outputs, offset 2 | 4 | 398563 | 363898 |

## Historical Cardputer ADV at 240 MHz

Measured against 068a0d9 with ESP-IDF 6.1.1 at -O2. Each cell gives the median cycle
count of 11 timed batches after a warm-up, alternating A/B and B/A. Initialization and
logging are outside the timed interval. Each batch uses the same destination for A and B.

| Case | Calls per batch | A | B |
|---|---:|---:|---:|
| RGB565 240 × 136 | 1 | 26377 | 4169 |
| RGB565 240 × 135, offset 2 | 1 | 28479 | 4151 |
| RGB565 239 × 133, offset 6 | 1 | 28059 | 4081 |
| RGB565 clipped 226 × 124 | 1 | 22821 | 22825 |
| RGB565 240 × 1 | 32 | 10118 | 3622 |
| WHITE4 240 × 135 | 1 | 13484 | 1113 |
| WHITE4 240 × 135, offset 4 | 1 | 13484 | 1127 |
| WHITE4 clipped 217 × 119 | 1 | 13566 | 13570 |
| WHITE4 240 × 1 | 32 | 6790 | 3270 |
| 8 kHz, 256 outputs | 4 | 87865 | 63494 |
| 22.05 kHz, 256 outputs | 4 | 92443 | 73631 |
| 32 kHz, 256 outputs | 4 | 95677 | 80792 |
| 44.1 kHz copy, 256 outputs | 4 | 1544 | 1552 |
| 48 kHz, 256 outputs | 4 | 100871 | 92293 |
| 48 kHz, 17 outputs, offset 2 | 16 | 27615 | 25579 |
| 48 kHz, 1024 outputs, offset 2 | 4 | 402663 | 367989 |

The clipped fallback took four extra cycles per call. The copy path took two extra
cycles per call. RAM execution includes the coefficient table in RAM. Placement and
cache effects in a flash build can change timings. These tests exclude decoding,
display transfer and application work, so they cannot predict overall FPS or CPU use.

Object .text plus .literal grew by 179 bytes for clear and 38 bytes for resampling.
Neither adds static writable storage. The tap table still occupies 1040 bytes.
The test's two large comparison buffers are only linked into this RAM image.
