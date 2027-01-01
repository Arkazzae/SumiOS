# ESP32-S3 cold boot in QEMU

This is a boot test for an emulated CPU and a disposable virtual disk.
The tests write only virtual flash. They never connect to a Cardputer.
It runs the [interactive Cardputer firmware](../README.md), a second build
with scripted key events and a diagnostic that checks display pixels.
The emulator has no radio, so [build.sh](build.sh) here builds all of its images
without [Espressif's Wi-Fi driver](../vendor/README.md). The sessions' test data
need the RAM that the driver takes.

## Run

Use the [native build prerequisites](../README.md#build-and-preview) plus
[Espressif QEMU](https://github.com/espressif/qemu/releases/tag/esp-develop-9.2.2-20260417) with its `esp32s3` machine and matching ROM. Put
`qemu-system-xtensa` on PATH or set `QEMU_XTENSA` to its executable path.
Run from the root of the repository.

```sh
make test-s3
```

`make test-s3-product` packs the system as a release has it, with the driver,
and starts it here to the first picture and a few seconds of its clock.
Wi-Fi is never switched on there.

The [buffer probes](../../../tests/device/bare_ram/README.md) run the
same fill and copy comparison at entry and from a scheduler callback.
The [core comparison](../../../tests/device/core_ram/README.md) checks
the S3 PIE clear and MAC16 resampler against the portable implementations.
The RAM download image and emulated image share the code, log validator
and memory bounds.

The build first runs the native reference and the ordinary RAM build.
It reuses the same generated QR strings, Inter glyphs and graphics sources.
The test programs use the same [RAM layout](../ram.ld), including
the 12 KiB stack and 64-byte guard. For cold boot, the entry reserves the
first 64 bytes of stack for a register window spill and saves the previous
stack pointer. The ROM download build keeps its original startup sequence.
Both window fixtures in `tests/device/window/app` are linked and checked
for unexpected relocations with the standalone Xtensa tools. The
[native window test](../../../tests/device/window/main/native.c) switches
between the two programs 100 times at the same virtual addresses. It
checks code, constants, callbacks, division, a pixel transform, globals
and zeroed BSS. A bad CRC and two wrapping segment lengths must all be
rejected before the next valid launch. The [fiber test](../../../tests/device/fiber/native.c)
switches three fibers 12,000 times across deep call chains, checks
WINDOWSTART after each spill and catches a deliberate stack overflow
with the canary. It prints the emulated cycles per switch. The physical core 1 timing,
cancellation and crash tests are not covered.

The individual test programs, maps and second-stage loader are under
`build/s3/boot`. The interactive images are under `build/s3/cardputer`.
Run `python3 -B targets/s3/boot/disk.py` to repeat the emulation against an
existing build. The host checks the ROM image trailers and the
resident SHA-256 values compiled into each loader, including the pin of
any [mapped code and assets](loader/README.md). It
creates temporary 8 MiB disks filled with 0xff before placing the images.
The startup, frame and fallback checks use QEMU snapshots. Comparing
SHA-256 before and after each run verifies that the backing file stayed
unchanged. The persistence test uses a separate writable copy. The disks
are removed on exit. The package build keeps a separate test archive.

## Development archive

`make s3-bundle` builds the interactive firmware and creates
`build/s3/sumios-s3-qemu.zip`. After extracting it to a new directory,
run the command in `README.txt` there. The UART should reach `@first`,
`@interactive` and `@timer-ok`. The command runs without networking and
discards changes to the virtual flash on exit.

The [packager](bundle.py) checks the board executable against the linked
images, both boot pins, the public key table and the table of official
packages against the apps partition. The archive has a fixed order and timestamps. It
includes the 8 MiB disk, per-region and per-app metadata, notices and
SHA-256 checksums. The native loader has a dedicated rescue slot and
the apps have a partition of their own. Keep this unsigned test disk out
of the web installer, published releases and update channels.

The [factory build](../install.md) uses the same board binaries and
adds the partition table for ROM backup and restore. Its image, installer
and checksums are generated separately. The installer refuses this QEMU
archive.

`make test-s3-apps` also builds the archive and [tests](../tests/test_bundle.py)
its exact contents. Tests boot the extracted disk, reject test firmware
and try mismatched packages. With the build tree still present and the
Xtensa tools on PATH, `python3 -BS targets/s3/boot/bundle.py --check`
reconstructs the archive and compares all bytes.

## Persistent sessions

The [scripted session](session.c) replaces the board's key driver.
It first opens System and checks the missing-sensor path. With `--apps`,
the test also supplies simulated accelerometer registers for Level. It
checks the 128 program writes, samples a 30° slope, presses Enter, exits
and checks that the sensor powers down. The next boot must recover the
calibration, and Python checks the SKV2 data independently.
The rest of the board program, including the timer interrupt, scheduler,
screen driver and [flash store](../store.c), stays the same. The runner
copies `session.raw` into a new temporary directory and starts a fresh
QEMU process on that copy for each boot. It compares all bytes outside
the 64 KiB settings window after every run.

The first session selects Polish, brightness 8/10, a two-minute screen
timeout and volume 6/10. Each later boot checks all four settings before
any input. The supplied [ADC registers](../tests/adc_model.h) must produce
a 65% reading. A volume change must start the ES8311, send nonzero samples
through the [simulated I2S ring](../tests/i2s_model.h) and power down.
The session saves a QR code and a 90-second preset on exit, then
types a note and waits for the scheduled save. The next boot appends a
character to the restored note. The third checks the values and opens QR
without changing any bytes on disk. The writing sessions also reopen QR
after flash operations to exercise cache restoration in package mode.

With packages, a separate copy of the saved data starts first setup in
Polish, skips the clock and searches for London. The test checks the
six-byte home record and starts a fresh QEMU process. Its first frame must
match the host's Polish home with an unknown clock. Searching for QR and
opening the saved code must leave every flash byte unchanged.

The runner independently checks the snapshot CRCs, wraps the generation
counter through zero and inserts an oversized timer value with a valid
CRC. A separate case removes the newest commit header and dirties the next
bank. Both damaged cases require the previous note to reappear, accept
the same edit and survive another reboot. The latter also requires a
sector erase. The [host model](../tests/test_store.c) injects failures
before, during and after each erase and program in a full bank rollover.

## Execution from flash

The system's code and constants are in the mapped part of its image. What
stays in internal RAM is named in [resident.list](resident.list), with the
reason for each group; [mapped.ld](mapped.ld) takes everything else.
`ramcheck.py` checks on each linked image that nothing that runs with the
caches off is in flash. The emulator has no cache that is off, so a fetch at
the wrong moment would pass here: only that check stands against it.

Use a host C compiler with AddressSanitizer and
UndefinedBehaviorSanitizer support. With the same toolchain as above, run

```sh
make test-s3-apps
```

This invokes the [app builder](../../../tools/apps/build.py) for all
repository apps and places its output in `build/s3/boot/apps`. The
instrumented primary and its matching loader go in `build/s3/boot/with-apps`.
Repeat this variant without rebuilding with
`python3 -B targets/s3/boot/disk.py --apps`.
The runner allows 15 seconds of host time between expected UART
markers, or 40 seconds for audio. Use `S3_QEMU_TIMEOUT=120` on a slow
machine. This setting leaves the firmware deadlines unchanged.

QEMU boots the product with the six starter packages from `apps.bin` at
0x530000. The separate `tour.bin` supplies the packages in [tour.txt](emulator/tour.txt)
for the scripted sessions. The [library](../card/README.md#apps)
reads the package headers through its view of the partition and the board
reports how many apps it found. The expected count comes from the source
manifests.

The package primaries omit all app sources. The [binding tool](catalog/bind.py)
checks each package against its ELF and generates the table of services and
the [gate](catalog/gate.h)'s table of official packages, with the older versions
from `updates/sumios-apps.list` if the tree has it. A list that does not parse
stops the build. The library finds
an app by its id and the gate checks the SHA-256 of its bytes in flash. The
[launch checks](catalog/map.c) take the page count from the size that passed:
up to four contiguous 64 KiB pages that end inside the app partition. They
are mapped to 0x43000000 for instructions and 0x3d000000 for data through
the same S3 MMU entries. The app window is entries 256 to 259. Entries the
app does not use are marked invalid, so nothing of a longer app stays
mapped. The system's mapped payload uses entries 16 to 53 and the library's
view 64 to 108. Every other entry stays free. The checks compare the SHA-256 of that size from the
first mapped byte with the same digest, validate the API and callback
addresses, then publish the service table at the SDK's reserved word. Any
refusal unmaps the whole window. A missing or changed package leaves the
launcher usable. USB staging holds a package in the 64 KiB app
page, so a longer one comes from the card.

A [host test](../tests/test_map.c) runs these checks over a flash image in
memory. It maps packages of one to four pages, refuses a changed byte on
each page with a repaired CRC, a pin shorter than its package, pins over
four pages, offsets outside the partition or one page past its end, and
callbacks outside the code. It also relaunches a four-page package after
a one-page one.

The diagnostic calls the original open, key, draw and close functions
through this mapping. It checks all 110 frames against the host builds,
including Level calibration, two Metronome beats and a Snake game
paused on close and restored on reopen. Calculator evaluates a power,
converts miles to kilometres and reopens its saved tape. Clock crosses the
Warsaw daylight saving boundary and leaves a countdown on the launcher.
Fishing charges a cast and reacts to a key release. Terminal lists long
names, reads a file and handles card removal. SD Notes saves and reopens
a note. Files navigates into a directory. Calendar saves an event, Paint
stores a BMP and Reader opens a text book. The Calendar reminder survives
all of those remaps. These cases use a [virtual FAT32 volume](../tests/files_disk.c)
and the real SPI protocol. The same tour drives first start, search,
both game covers, launch from Games, Settings, icon styles, QR and
return to the carousel. Music opens a test album and pauses a silent
track before stopping playback. IR Remote uses a register model.
Recorder saves a silent WAV file and starts replay. Tuner opens the
virtual microphone, changes mode and adjusts its reference frequency.
Passwords starts creating a vault and closes during key derivation.
Keyboard and Mouse goes through local mode, USB setup, a key press,
tilt, slides and shortcuts. Exiting must release both input reports
and restore the serial pins in the [controller model](../usb/README.md).
Host callbacks also run under ASan and UBSan. The host and emulator fill
the shared 64 KiB page with different byte patterns before setup and after
leaving a game. The frame checks catch any visible stale pixels. A running
game also checks that the shell and transfer buffers are unavailable.
The diagnostic then alternates QR and Level 100 times, checking the stack
guard after each pair. The system clears each app's declared state on
entry and exit, with a limit of 48 KiB per app. Each runs
at system privilege. There is no general package isolation or preemption.

## Card and USB

A [separate keyboard fixture](card.c) uses a [simulated SPI device](../tests/card_model.c)
and a fragmented FAT32 file. It checks a signed update, then the same file
with one bit changed, then loses the card mid-file. The runner compares
every byte of the disk: looking at an update writes nothing. [Another
test](../../../tests/device/card_apps/native.c) opens apps from a card.

The [USB fixture](transfer.c) starts with Level missing from flash. It
substitutes the endpoint and keys, checks an explicit refusal, then
confirms a fresh request and compares each response with the Python
client's expected bytes. Level must be back in the pages it had, with no
other change outside the settings, which keep when each app was last
opened. The next boot launches it from the carousel with no SPI3 access.

## What the tests cover

Each run starts with the emulated ESP32-S3 ROM. The ROM reads the loader
at offset zero. The [loader](loader/) in the package build checks native
A/B records first. The factory path tries the primary at 0x20000 and
then the fallback at 0x2a0000. The layout is fixed. The loader reads no
partition table. The runner checks
the ROM banner and ordered UART0 output.

| Disk | Modification | Required result |
| --- | --- | --- |
| direct.raw, scheduled.raw | Direct and scheduled buffer comparison | 11 nonzero timing rows from each |
| kv.raw | Scheduled commits to a 64 KiB NOR model in RAM | Recovery after a torn header, bank reuse and read failure handling |
| file.raw | Fixed two-way USB transcript and RAM FAT32 disk | Refuse the first offer, upload, download and verify all bytes |
| bench.raw | Full mapped renderer | Three assembly comparisons and all 36 graphics cases |
| window.raw | Two different programs at one virtual address | 100 remaps, bad CRC and wrapping segment sizes rejected, first program runs again |
| multipage.raw | [Test packages](../../../tests/device/multipage/) of four pages and one page, four copies with one byte changed on page 0 to 3 and a valid CRC, a copy in the last four pages | The four-page app's code on its last page reads all its constants, 20 relaunches leave entries 257 to 259 invalid after the one-page app, each changed copy and a copy one page past the partition end are refused with the window unmapped |
| update.raw | Signed public list and separate test key | [Signature and image checks](../update/README.md), damaged and truncated input rejected |
| core.raw | Separate graphics and resampling comparison | Identical results and all 22 rows present |
| cardputer.raw | Interactive firmware and its own loader | The first picture, of the first setup with `--apps`, matches the host's and two timer interrupts wake the scheduler |
| session.raw | Scripted keyboard and writable temporary copy | Persistent edits, read-only reopens and recovery after damaged commits |
| disk.raw, twice | None | Primary emits all 12 or 110 reference CRC32 values and `@desktop-ok` |
| hid.raw, only with `--apps` | [Simulated USB host](hid_session.c) and no sensor | Check local startup, Ctrl+U, device descriptor, configuration, key press and release, mouse movement, exit with button down and return to serial mode |
| portal.raw, only with `--apps` | [Simulated USB Ethernet peer](portal_session.c) | Open System → C → P, configure NCM, pair over TCP with the displayed code, load a picture as fast as full speed USB allows, exit with the first reply not acknowledged and verify the serial pins and cleared session |
| ip_qemu, after the disks | [OpenCores Ethernet and slirp](../../../tests/device/ip_qemu/run.py) with `restrict=on` | DHCP lease from slirp, 256 KiB each way with matching SHA-256, TLS request to a local `openssl s_server` |
| vault.raw, only with `--apps` | FAT32 and fixed test salt and nonces | Verify the empty and populated SV01 files against OpenSSL, close and reopen the saved account, and check the TOTP MAC |
| recovery.raw, only with `--apps` | [Illegal instruction, endless loop, keys](recovery_session.c) and a writable temporary copy | Three restarts: the fault and the hang leave a record with an address in code and the app does not reopen, Settings erases the store, the first start follows and no byte changes outside the volume |
| start.raw, only with `--apps` | [Keys](start_session.c) on the board as delivered and a writable temporary copy | Two restarts: the first setup opens and is finished, G0 in it and after it stays in the shell, the home screen opens after the restart, and again after its record was damaged |
| arena.raw, only with `--apps` | [Takes of the arena](arena_session.c) with the [large test package](../../../tests/device/large_app/large/app.c) in place of Radio and four emulator apps on virtual microSD | 48 takes from every kind of owner, a cancelled and a refused one. Then keys open and close the large app 20 times, first over a playing tune: its checksum is right, keys during the wait reach nobody, the home picture is the same each time. Then it stays open and goes on as its other table and back 24 times with `os_become`, past a service that lets go, one that does not and a change given up with Esc: each table finds its memory clean, the rest of the app page too, and the heap is as before. At the end both tables put data into vacant pages of flash and read it there. Music and News work afterwards. Game Boy, SNES, Sega 8-bit and PC Engine open from the card. The test checks their built-in games and card files, including Color and Game Gear. |
| voice.raw, only with `--apps` | Synthetic microphone, FAT32 and FAT16 cards | Save a silent WAV, reopen, pause, resume, stop and remove the card. Play a silent 48 kHz MP3 across a QR launch and close |
| card.raw, only with `--apps` | Signed test file | Verify the file, reject a changed byte, recover from removal, keep every app and every byte of flash |
| transfer.raw, only with `--apps` | USB requests and Level missing from flash | Decline, accept, install, check all flash bytes outside the settings and launch after reboot |
| bad-app.raw, only with `--apps` | One bit changed in the final QR package byte | The launch is refused, QR leaves the list and the home frame matches |
| changed-app.raw, only with `--apps` | Same change with recomputed CRC | The launch is refused too, but QR stays in the list: nothing says that it is damaged |
| mapped-error.raw and mapped-tail.raw, only with `--apps` | First or last byte of mapped firmware changed | Rescue starts |
| changed-level.raw, only with `--apps` | Last Level byte changed with recomputed CRC | QR runs, Level is refused and stays in the list |
| fallback.raw | One bit changed in primary data | Rescue reaches the RAM desktop and leaves a writable disk byte-for-byte unchanged |
| trial.raw | Two software resets, the second after a watchdog interrupt | Confirmed primary restarts, then the unconfirmed primary is skipped and rescue starts |
| stops.raw | A [confirmed primary that resets itself](stops_test.c) on every start | Three starts, then the loader's `S3:stopped three times` and the rescue with its message |
| rtc.raw | The [clock's record in RTC memory](rtc_test.c) over two resets of the core | The clock starts unset, then goes on twice |
| guest.raw | [Another firmware's file](../guest/qemu/) in the library's last pages and a writable temporary copy | The system installs it and starts it. Three times it finds its memory, its pages, both caches and the watchdogs as ESP-IDF's second stage leaves them and restarts the CPU. Then the system is back, removes it, and outside its room only the records of B and of the guest have changed |
| flow.raw | The packaged board, the same guest on a virtual card and a writable temporary copy | Keys go through the first setup, copy the guest from the boot menu and start it. After three short runs the page says why SumiOS is back, the guest is removed, and the next start goes through the window to the home screen |
| rejected.raw | One bit changed in each program | Loader emits `S3:halt` and remains silent for at least one second |

The [graphics benchmark](../../../tests/device/bench/README.md) probes
indexed loads before comparing the vector routines. The pinned QEMU
version has a one-word bias. Only the emulator benchmark compensates
for it. The hardware loops keep their original addressing.

The interactive build uses the board drivers. QEMU cannot verify the
physical panel, keyboard, USB reset sequence or actual clock speed.
The diagnostic primary runs the same keyboard dispatch sequence, QR encoder,
carousel and S3 vector fill as the RAM diagnostic. Each checksum covers
all 64,800 bytes of a freshly composed picture, in column order. The native
renderer supplies the expected values. The test substitutes fixed keyboard and
display status for the System screen. It does not initialize a panel,
scan physical keys or run an interactive session.

The independent fallback checks that startup cleared a 64-byte scratch
area, writes a pattern and verifies it. It reports `!recovery-bss` or
`!recovery-ram` on failure. On success it starts a separate five-tool
desktop with built-in QR, no settings driver and no app mapping. The
test checks the `Rescue RAM` launcher frame and timer wakeups. The
[trial test](loader/README.md) does not verify physical watchdog reset.

The [native update test](../tests/test_ota.py) uses a separate loader
and a disposable signing key. It checks installation from a fragmented
card into B, rejection of altered data, recovery from an interrupted
trial, confirmation of B, and a second trial in a preloaded A. It compares
the entire disk after each run and checks that the normal loader rejects
the test key. See the [update format and limits](../update/README.md).
The emulator cannot establish a hardware root of trust or verify physical
power loss. The host tests for image selection also run under `make test`.
