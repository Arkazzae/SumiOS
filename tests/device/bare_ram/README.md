# ESP32-S3 RAM startup and buffer probes

Use the [native toolchain](../../../targets/s3/README.md) to build the pair
from the repository root. No serial port is opened by these commands.

```sh
sh tests/device/bare_ram/build.sh
python3 -BS tests/device/bare_ram/run.py
make test-s3
```

The first probe calls the measurement routine at entry. The second runs
it as a one-shot task in the [SumiOS scheduler](../../../targets/s3/scheduler.c).
Both link the same measurement, fill and copy objects, compiled at -O2.
They use the desktop's startup, 12 KiB stack and image checks. The emulated
versions report on UART0. The suite checks all 11 batches for each path.

For the USB run, close serial monitors, install pyserial on Windows and choose a
Cardputer ADV running SumiOS in slot A. Both probes require the 40 MHz
crystal setting left by the ROM. The runner alternates order and measures
the interval from MEM_END until it reads the ready marker. The reported
time includes USB and host scheduling.

```sh
python3 tests/device/bare_ram/run.py PORT --bare-only
python3 tests/device/bare_ram/run.py PORT --pairs 2 --expect-apps 17
```

Omit `--expect-apps` to allow any reported count. Use `--expect-native`
instead for a board running the native desktop. The runner locks the port,
checks RAM segments and entry, identifies the chip and uses the ROM RAM
commands. It attempts a hard reset in `finally` and checks the installed
boot log. No slot selection or flash operations are issued. If the USB
port stops responding, reconnect the device and verify the normal SumiOS
boot before continuing.

## Native Cardputer ADV at 40 MHz

Two pairs ran in direct, scheduled, scheduled, direct order. All 44
batches passed the data and guard checks. Each cycle count covers 16
operations on a 1,536-byte buffer. The host intervals include USB latency
and are too short to resolve the cost of one scheduler dispatch.

| Entry | Image bytes | Host ready times, ms | Fill cycles | C copy cycles | PIE copy cycles |
|---|---:|---:|---:|---:|---:|
| Direct | 1648 | 0.510, 0.332 | 2098 | 15677 | 3420 |
| Scheduled | 1808 | 0.361, 0.331 | 2098 | 15677 | 3420 |

The runner verified the installed slot, version and listed app count
after the last hard reset.

## Historical Cardputer ADV measurements

These results predate the native pair. The old bare image used a 4 KiB
stack. The reference initialized FreeRTOS on ESP-IDF 6.1.1 at 80 MHz and
switched to the 40 MHz crystal before the probe.

| Bytes | Bare | IDF |
|---|---:|---:|
| Image | 992 | 88064 |
| Loaded IRAM | 864 | 64488 |
| Loaded DRAM | 52 | 23440 |
| Loaded RTC | 0 | 36 |
| ELF BSS | 7344 | 5072 |

Bare BSS includes the stack reservation. IDF allocates task stacks separately.
Loaded segment counts exclude alignment holes, runtime heap and zeroed storage.
They do not estimate the RAM available to a full system.

Elapsed milliseconds on the host from issuing ROM MEM_END to reading @ready,
excluding download and reset, including USB and host scheduling, in run order:

| Run | Image | ms | gfx_fill16 | C copy | PIE copy |
|---|---|---:|---:|---:|---:|
| 1 | Bare | 0.310792 | 2099 | 15658 | 3403 |
| 2 | IDF | 10.523167 | 2182 | 15660 | 3638 |
| 3 | IDF | 10.541958 | 2182 | 15660 | 3638 |
| 4 | Bare | 0.346125 | 2099 | 15658 | 3403 |
| 5 | Bare | 0.326167 | 2099 | 15658 | 3403 |

A sixth run (IDF) returned the ROM ACK but no marker. USB stopped responding.
After USB re-enumeration a hard reset verified system_a 0.1.0-alpha.6, 16 listed.
The two complete pairs show a large startup difference, with limited precision
on the sub-millisecond path. No inference about full SumiOS boot time follows.

Cycle columns are per-start median CCOUNT deltas across 11 batches after warm-up.
Order reverses each batch. Each batch calls the function 16 times on the same
1536-byte aligned destination with guard words. Verification checks each result
word and both guards after each batch, outside the interval. The actual SumiOS
RGB565 fill operates on 768 halfwords. C copy uses four words per iteration,
PIE uses four 128-bit loads and stores. Only disjoint 16-byte aligned fixed
buffers are supported. GCC -O2 compiled the common objects once. Disassembly
shows real calls and identical function sizes (51, 33 and 34 bytes respectively).
Placement and bus activity can still affect timings.

PIE reduces copy cycles by a factor of 4.60 bare and 4.30 with IDF compared to
the explicit C loop. This does not benchmark libc memcpy, DMA, Wi-Fi, BLE, VPN,
display transfers or application throughput. No radio stacks run here.
