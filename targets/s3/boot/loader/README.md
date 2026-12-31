# ESP32-S3 second stage

Both the interactive and diagnostic builds use this loader. Tests use
a temporary 8 MiB disk in QEMU. The ROM
loads this stage at reset from offset zero. Its stack and code windows sit
above the staging area. At entry, reset the register windows and
reserve a caller frame for the Xtensa window spill handler. Keep the ROM
exception vectors. Undo the ROM's divider first, so all of this runs at
40 MHz ([why](../../clock.md#the-loader)). Clear the two automatic flash boot watchdog flags and
set the ROM's in-memory flash geometry before reading beyond 2 MiB.

The [image tool](../../image.py) checks both envelopes, including padding, XOR checksum
and appended SHA-256. It pins the length and SHA-256 of each resident
factory image in the loader. Changing a factory pin requires rebuilding
the loader. The package build can also boot a signed native image.
The ROM SPI read function stages one resident image at a time in the 128 KiB of
data RAM from 0x3fca0000. Each loaded segment is at most 64 KiB. Only
zeroed BSS, stack and guard may extend past the staging area, to the cold boot
limit at 0x3fce7000. The final jump has no return address. Startup switches
stacks and prepares a fresh spill frame before the first BSS write.
That lets BSS and the stack reclaim the loader's aliased code, data and
old stack while staying below the app ABI word at 0x3fce9700. The loader
knows nothing of the [RAM plan](../../README.md#memory-and-controls): the
system sets its own cache sizes and clears its planned buffers, some of
them above that limit, after it has left the loader's stack. The
[internal SRAM map](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=403)
describes the instruction and data aliases.
The hash covers the staged file. After checking both segment layouts, the
fixed entry address, the data's address and the startup literals, the loader
copies code into IRAM and moves data down. The application sets up its own
stack and clears BSS.

## Boot screen

The package loader (`--ota`) draws the [SumiOS logo and bar](screen.c) at
40 MHz before checking the images. The first frame uses 81,000 bytes of the
staging area before the first read. Later draws use stack buffers of four
display rows at a time. The bar advances with the bytes checked in a signed
slot and the mapped payload. Trying a fallback keeps the furthest point reached.

The word at `0x5000002C` in RTC slow RAM holds progress until a primary
image passes the checks. A successful draw then leaves a single-use hint.
The [panel driver](../../panel.c) consumes it and checks MADCTL before
reusing the lit panel. If the check fails or an older loader left no hint,
the system resets the display and draws the logo before scanning the app
catalogue.

## Early boot menu

A compatible primary adds `S3PICK01` and a zero word after the 44 bytes of
`S3MAP001`. [image.c](image.c) checks the resident digest and the bounds of
this extension before [pick.c](pick.c) reads the settings and guest record.
The keyboard can queue a short press of Esc during the mapped hash. Its
duration counts towards the [shortcut](../../guest/README.md#the-choice).
Only after the mapping passes does [menu.c](menu.c) act on the keys.
The loader puts the result in the primary's RAM copy at data offset 52.
A new boot always starts with a fresh word. An older primary has no extension,
and an older loader leaves the word at zero for the system's own shortcut.

The menu reads flash only. Setup, trial, recovery and an interrupted copy
take precedence. A PIN leaves the menu request for the system to handle
after unlocking. The loader checks a guest's record again before handing a
direct start to the [verified primary](../../guest/enter.c). Settings and
card access also belong to the primary. The normal confirmation watchdog
starts after the menu. Run `make build/host/test_s3_menu` and
`build/host/test_s3_menu` to test the timing, settings and display.

## Memory while loading

All addresses on the data bus. Image data stays in the staging area until
every check has passed.

| Memory | What is there |
| --- | --- |
| 0x3fc90000 to 0x3fca0000 | The image's code, written through its instruction address 0x40380000. Its data may start above the code's end |
| 0x3fca0000 to 0x3fcc0000 | The staged file. Its data may stay at 0x3fca0000 |
| 0x3fcc0000 to 0x3fcc8000 | Up to 32 KiB of zeroed menu workspace, including the read-only settings scan. The system can reuse it after the jump |
| 0x3fcdb700 to 0x3fce2700 | The loader's code, at 0x403cb700 |
| 0x3fce2700 to 0x3fce7700 | The loader's data and its stack |
| From 0x3fceee34 | The ROM's own data |

Code ends at 0x3fca0000 at the latest and data at 0x3fcb0000, so no image that
the loader takes reaches the loader before the jump. After it, the system's BSS
and stack may use the loader's memory.

The data's address is the only one that comes from the image. It is read after
the hash of the whole file, and must be:

- a multiple of 64,
- not below the end of the code: 0x3fc90000 plus the code's length, rounded up to 16,
- not above 0x3fca0000, so that a forward copy moves the data.

The BSS begins behind the data, rounded up to 16. The top of the stack is at
most 0x3fce7000, wherever the data lies. So the size of the system's code
window can change without a change to the loader. A loader from before this
rule takes only 0x3fca0000, and no release had one.
[An update](../../update/README.md) does not replace the loader, so once a
release is out, an address outside these bounds needs an update path of its
own. [cases.py](cases.py) lists the edges, for the loader and for the image
tool.

The package desktop and full graphics test also have [mapped sections](../mapped.ld).
The first 44 bytes of resident data hold `S3MAP001`, a byte count and the
eight SHA-256 words of this payload in little-endian order. The payload
starts at offset 0x20000 within the primary slot. The builder fills the
gap with erased bytes. The factory mapping can use up to 0x260000 bytes.
For a signed A/B image the entire file must fit within 0x260000 bytes,
including the resident image and gap. The [slot selector](slots.c)
checks this whole file against the signed digest before attempting a map.

After checking the resident hash, the loader [maps](../mapper.h) the
payload starting at MMU page 16. The code at 0x42100000 is all of the system's
but what [resident.list](../resident.list) names. Read-only data follows it in
the 0x3c100000 alias of the same pages. The loader checks the digest through
that alias before copying the resident code or starting it. The app window at
entries 256 to 259 is independent. Flash writes, page changes, startup and
interrupt vectors are among what stays. The rescue image cannot request a
mapping. See the [S3 memory map](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=405).

A missing ROM flash descriptor or a failed geometry setup reports
`!flash-config` and stops before either slot is considered.
The package loader tries [native updates](../../update/README.md)
in descending version order. If none boots, or in a build without A/B,
it tries the pinned factory image at 0x20000 and then the rescue at
0x2a0000. If both fail, the loader reports S3:halt and spins.

Before entering a verified primary, the loader records its SHA-256,
slot and a pending flag in the first 40 bytes of RTC slow RAM. It arms timer
group 0's watchdog for a digital core reset after 16,000 ticks with
an APB divider of 40,000. The interactive primary normally confirms after
a first frame and two scheduler wakeups. A new signed trial also needs
20 seconds of scheduler progress and a persistent confirmation in flash.
Confirmation clears the flag and stops the watchdog. The package build then
uses it for its own [hang guard](../../README.md#errors-and-hangs). A software or
watchdog reset before confirmation skips the matching slot and digest.
Power-on ignores the RTC marker. The flash trial markers survive power loss.

## Stops in a row

The next word, at 0x50000028, [counts](trial.h) how often the system stopped
in a row. The loader does it, so a stop before the system's first line counts
as well. It decides by the reset cause at 0x60008038:

| Cause | Left by | Count |
| --- | --- | --- |
| 3, 12 | Software: the fault handler, and a restart that the system wants | + 1 |
| 7, 8, 9, 11, 13, 17 | Watchdogs: a missed trial, the second stage of the hang guard | + 1 |
| 1 | Power, and the reset button through the chip's enable pin | 0 |
| 21, 22 | The USB host, through the serial port or JTAG | 0 |
| All others | Deep sleep, brownout, a reset of the RTC domain | 0 |

The numbers are those of the chip's reset causes. Which one the button and the
host give on the Cardputer ADV has not been checked on a device.

At 3 the loader tries no slot, writes `S3:stopped three times` and starts the
rescue. It leaves the 3 for the rescue to show, and the next start takes it for
0, so the system gets another three. A failed trial goes its way as above and
counts too. This ends a loop between two bad slots, which each start would
otherwise leave for the other.

The system writes 0 after 60 seconds of scheduler time. Before a restart that
it wants, it writes 255, which makes the coming start 0. The word carries its
own complement and a tag. Any other value is a 0. If the rescue is damaged as
well, the loader halts, and the button or power tries the system again.

The [test fixture](../trial_test.c) checks the configuration, runs an
abbreviated interrupt stage and triggers software resets in QEMU. Automatic
watchdog reset and RTC retention still need a physical test. There is no
deadline for a stuck ROM call before the trial.
Replacing the loader would also replace the hashes.
The loader checks signed [system updates](../../update/README.md). It does not implement hardware secure boot.

The [boot test](../../tests/test_boot.c) runs the whole `boot()` on the host
with every reset cause, damaged counts, one system and two signed slots.

Run `make build/host/test_s3_loader && build/host/test_s3_loader` from the
repository root. Python generates fixtures without esptool. The test
corrupts each byte in turn, simulates a failed read, rejects two bad slots
and checks malformed headers with recomputed hashes. The emulator build
also runs the same C selector against the two actual binaries on the host.

Reference locations in Espressif's ESP32-S3 sources (v6.1):

- [Technical reference manual, chapters 12 and 13](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=665)
- [QEMU timer group implementation](https://github.com/espressif/qemu/blob/esp-develop-9.2.2-20260417/hw/timer/esp_timg.c)
- [ROM address map](https://github.com/espressif/esp-idf/blob/v6.1/components/esp_rom/esp32s3/ld/esp32s3.rom.ld)
  and [SPI flash ABI](https://github.com/espressif/esp-idf/blob/v6.1/components/esp_rom/include/esp_rom_spiflash.h)
- [Memory layout](https://github.com/espressif/esp-idf/blob/v6.1/components/bootloader/subproject/main/ld/esp32s3/bootloader.memory.ld.in)
  and [register descriptions](https://github.com/espressif/esp-idf/tree/v6.1/components/soc/esp32s3/register/soc)
