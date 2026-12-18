# ESP32-S3 cold boot in QEMU

This is a boot test for an emulated CPU and a disposable virtual disk.
It contains no installer. It cannot replace the firmware on a Cardputer.
The [interactive RAM experiment](../README.md) remains a separate build.

## Run

Use the [RAM build prerequisites](../README.md#build-and-preview) plus
Espressif QEMU with its `esp32s3` machine and matching ROM. Put
`qemu-system-xtensa` on PATH or set `QEMU_XTENSA` to its executable path.
Run from the root of the repository.

```sh
unset IDF_PATH
sh targets/s3/boot/build.sh
```

The build first runs the native reference and the ordinary RAM build.
It reuses the same generated QR strings, Inter glyphs and graphics sources.
The two CPU test programs use the same [RAM layout](../ram.ld), including
the 12 KiB stack and 64-byte guard. For cold boot, the entry reserves the
first 64 bytes of stack for a register window spill and saves the previous
stack pointer. The ROM download build keeps its original startup sequence.

The individual test programs, maps and second-stage loader are under
`build/s3/boot`. Run `python -B targets/s3/boot/disk.py` to repeat the
emulation against an existing build. The host checks both esptool image
trailers and the full-file SHA-256 values compiled into the loader. It
creates sparse 8 MiB disks in a temporary directory, uses QEMU snapshots,
checks that the backing files have not changed and removes them on exit.
There is no combined disk in the build output.

## What the tests cover

Each run starts with the emulated ESP32-S3 ROM. The ROM reads the loader
at offset zero. The [loader](loader/) tries the primary at 0x20000 and,
on validation failure, the fallback at 0x2a0000. These offsets belong to
the synthetic fixture. No installed partition table or OTA metadata is
parsed. The runner checks the ROM banner and ordered UART0 output.

| Disk | Modification | Required result |
| --- | --- | --- |
| disk.raw, twice | None | Primary emits all 12 reference CRC32 values and `@desktop-ok` |
| fallback.raw | One bit changed in primary data | Fallback emits `@recovery-check`, then `@recovery` |
| rejected.raw | One bit changed in each program | Loader emits `S3:halt` and remains silent for at least one second |

The primary runs the same keyboard dispatch sequence, QR encoder,
carousel and S3 vector fill as the RAM diagnostic. Each checksum covers
all 64,800 bytes of a freshly rendered RGB565 frame. The native renderer
supplies the expected values. The test substitutes fixed keyboard and
display status for the System screen. It does not initialize a panel,
scan physical keys or run an interactive session.

The independent fallback checks that startup cleared a 64-byte scratch
area, writes a pattern and verifies it. It reports `!recovery-bss` or
`!recovery-ram` on failure. This demonstrates a second boot path only.
Recovery menus, installation, repair and automatic rollback after a
runtime failure remain future work.

The loader pins both payloads at build time. Modifying either requires
rebuilding the loader. These digests detect corrupt or mismatched payloads
when the loader itself is trusted. The emulator test does not establish
a hardware root of trust, authenticate updates or verify power-loss
recovery. The host tests for image selection also run under `make test`.
