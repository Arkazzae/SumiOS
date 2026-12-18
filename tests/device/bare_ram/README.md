# ESP32-S3 RAM startup and buffer probes

Close serial monitors. Use a Cardputer ADV with SumiOS already selected in slot A.
From the repository root with the Espressif GCC 15.2 S3 wrapper and Python esptool
5.7 on PATH, the first build works with IDF_PATH unset. It links no libraries.

```sh
sh tests/device/bare_ram/build.sh
python tests/device/bare_ram/run.py PORT --bare-only
```

For the paired run, activate ESP-IDF 6.1.1 using the same toolchain. Build the
standalone image first, since the reference links the same three probe objects.

```sh
sh tests/device/bare_ram/build.sh
out="$PWD/build/bare_ram/ref"
IDF_COMPONENT_MANAGER=0 idf.py -C tests/device/bare_ram/ref -B "$out" -DSDKCONFIG="$out/sdkconfig" build
python tests/device/bare_ram/run.py PORT --pairs 2 --expect-apps 16
```

Omit --expect-apps to allow any reported count. The runner locks the port,
checks RAM segments and entry, identifies the chip and uses the ROM RAM commands.
It attempts a hard reset in finally and checks slot A and the app list. No slot
selection or flash operations are issued. If the USB port stops responding,
reconnect the device and verify the normal SumiOS boot before continuing.

The freestanding entry uses the ROM's existing windowed ABI context and USB
Serial/JTAG connection, sets up a 4 KiB stack and clears BSS. See the ESP32-S3
Technical Reference Manual, System and Clock and USB Serial/JTAG registers.
This is a download-mode experiment, with no exception vectors or cold boot path.
The uniprocessor pure RAM reference starts with IDF configured for 80 MHz,
logging off, then temporarily switches to the 40 MHz crystal in app_main.
Both probes check XTAL and divider 1 before the USB marker and run with
interrupts masked. Only the reference initializes the RTOS.

## Cardputer ADV measurements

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
