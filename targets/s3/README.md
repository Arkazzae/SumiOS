# Native SumiOS for the Cardputer ADV

The system boots a five-tool desktop from flash or temporarily over USB.
The loader, startup, scheduler, flash store, keyboard and display drivers
live here. It reuses the SumiOS renderer, fonts, icons and QR app.
It runs on one core with static memory. The other core has
[Espressif's closed Wi-Fi driver](vendor/README.md), or, while a large app is open,
[sends a part of its pictures](#pictures-from-the-second-core). The interactive
flash build keeps notes, a timer preset, QR records, volume and display preferences
across boots. The package build has a [read/write microSD driver](card/README.md)
and supports [signed native A/B updates](update/README.md) on a disposable
QEMU disk. It can also check the signature of a `.update` file. The temporary
USB builds keep changes in RAM until reset.

The system is installed on one Cardputer ADV and starts from its flash.
[What works](../../docs/owner/README.md#what-works) says what has run there. The
[USB installer](install.md) replaces the entire flash, saves a private
backup and can import settings. Tests use a ROM model and disposable QEMU
disks. Builds and emulator tests never connect to a physical board.

## Build and preview

Use [Xtensa GCC 15.2](https://github.com/espressif/crosstool-NG/releases/tag/esp-15.2.0_20251204) with the `xtensa-esp32s3-elf-gcc` wrapper, a host C
compiler and Python 3.9 or later. Put the tools on PATH. The build also
looks for the compiler under `~/esp/tools/tools` and `~/.espressif/tools`.
No SDK setup script, ESP-IDF, FreeRTOS, esptool or Python packages are
needed for either build. The package build fetches Espressif's Wi-Fi libraries
once, by their SHA-256. `S3_VENDOR_ON=0` in its environment leaves them and
Wi-Fi out. Both builds use compiler headers, arithmetic helpers
from libgcc and the chip's mask ROM. The package build also uses the
standalone compiler's libm for Level and Calculator. Our [image tool](image.py) converts
linked ELF files into the ROM's two-segment format and validates the RAM
layout, entry, stack, padding, checksum and digest.

```sh
make s3
python3 targets/s3/run.py
```

| Target | Output under `build/s3` | Additional requirements |
| --- | --- | --- |
| `make s3` | RAM diagnostic `ram.bin`, interactive `demo.bin`, cold boot `cardputer/{loader,primary,rescue}.bin` and PNG previews | None |
| `make s3-apps` | RAM images, `cardputer/with-apps/` and `boot/apps/apps.bin` with apps executed from flash | Xtensa objdump from the same toolchain, host ASan and UBSan |
| `make s3-bundle` | Package build and [native development archive](boot/README.md#development-archive) in `sumios-s3-qemu.zip` | The standalone compiler distribution with its licence notices |
| `make s3-factory` | Package build, `sumios-s3-factory.zip` and [portable installer](install.md) `sumios-s3-install.pyz` | Same as `make s3-bundle` |
| `make s3-release` | The above and the [files of a release](../../docs/releasing.md#the-files) that need no key, in `build/release` | Same as `make s3-bundle` |
| `make test-s3-release` | The release tools on this build, with keys made for the run, and what they must refuse | Same as `make s3-bundle`, and the openssl command |
| `make test-s3-product` | The product with its Wi-Fi driver, started in the emulator to the first picture | Same as `make s3-bundle`, and Espressif QEMU |
| `make test-s3` | Board startup, scheduled input and drawing, persistent edits across reboots, 12 diagnostic frames and fallback tests | Espressif QEMU with its ESP32-S3 ROM |
| `make test-s3-apps` | Those tests plus package execution, signed A/B updates, rollback and boot of the development archive | Bundle prerequisites, QEMU and the openssl command |

Use `PYTHON=/path/to/python3` to choose another interpreter. Timer, Stopwatch,
System and Notes are built in. The optional build runs QR, Level, Metronome,
Snake, Calculator, Clock, Fishing, Terminal, SD Notes, Files, Calendar,
Paint, Reader, Music, IR Remote, Recorder, Tuner, [Passwords](app.md#passwords-and-2fa),
[Keyboard and Mouse](usb/README.md), Weather, News, Nami, Chat, Mail, FTP,
GitHub, Docker, Radio, SSH and VPN from packages. The system has no list
of them: it shows the apps it [finds in flash and on the card](card/README.md#apps).
The last eleven use the [network services](svc/README.md) over Wi-Fi. The
tour opens 30 of 34 packages. It runs without a network, so Radio and VPN stay
closed. NES and PICO-8 have a test of their own, which also installs Game Boy
and SNES from a virtual microSD card. Use only disposable test credentials in
the native vault.

Keyboard and Mouse starts disconnected. Ctrl+U switches the USB port
between serial and wired HID. Tab cycles through typing, mouse, slides
and shortcuts. Tests use a simulated USB host. Physical USB HID still
needs a board check. Over Bluetooth it uses our own [host](ble/README.md)
above [Espressif's controller](vendor/README.md#bluetooth).

In this build, Settings → Update installs a [signed update from the card](update/README.md).
Settings → Portal has the [USB Portal](net/README.md) and a row to
[transfer a file or install an app over USB](transfer.md). The small
launcher of the test sessions has them under System, C, with a
[check of the card](card/README.md).
A trusted computer with an NCM
driver can pair at `http://192.168.77.1` and transfer files. G0 keeps it
running behind the launcher and small apps. Esc on its page closes
all Portal sessions and restores the serial port. Tests use a simulated
cable. **Wi-Fi Portal** in the same place serves the same pages to the own
network, [with some of them kept for the cable](net/README.md#over-wi-fi).
The app partition, `cardputer/with-apps/apps.bin`, holds the six apps in [preinstalled.txt](../../apps/preinstalled.txt). The system recognizes all built packages. The [test tour](boot/emulator/tour.txt) uses a separate image. Use a spare card with
backed-up data. File operations are experimental and can modify the card.

Without a port the check stays offline. The first twelve diagnostic frames
cover all five carousel selections, all five views, the enlarged QR
code and the return to the original selection. The native executable runs the same
navigation sequence and writes little-endian RGB565 frames. See the PNGs in
`build/s3`. Each device checksum covers all 64,800 bytes of a picture, column
by column from the left, each from top to bottom. An `F` line's two numbers
are the CPU cycles that compose the picture and that show it: the first is
the work done once a picture, the second includes composing the strips, which
overlaps the wire, and the wait for the refresh.
The [package tour](tour.c) compares 122 frames with a simulated card
and USB host. Matching CRC32 values check the source pixels. The loader also checks three
pixels in display RAM. Neither test checks the visible image or physical
keys. The build runs the native [QR tests](app.md) and offline loader tests
for memory layout, allowed ROM commands, telemetry and reset on error.

## Temporary run

Python 3 on macOS and Linux uses the [native serial driver](../../tools/s3_tty.py).
Windows requires pyserial. Close serial monitors and use a board
that already boots SumiOS from slot A.
Replace PORT with the USB serial device. Set the expected version and count
to match the installation. These checks happen after reset.

```sh
python3 targets/s3/run.py PORT --expect-version 0.1.0-alpha.6 --expect-apps 17
```

For two minutes of interactive use starting directly on the launcher, run
this instead. The demo checks the first frame and skips the diagnostic tour.
Both commands default to the version and count above.

```sh
python3 targets/s3/run.py PORT --demo --hold 120
```

The runner takes the shared device lock. Our [serial transport](../../tools/s3_serial.py)
uses the [ROM protocol](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/serial-protocol.html)
to synchronize and check the chip ID and download mode. It sends
two checked segments through the [RAM adapter](rom.py) using MEM_BEGIN
and MEM_DATA, then MEM_END with the
entry address. It reports elapsed host time from MEM_END to the ready packet
(including USB scheduling, excluding the download and peripheral setup),
panel readback, keyboard configuration status, frame checksums and cycle
counts for rendering and SPI writes. No typed content is sent. The automatic
sequence runs before input polling. After the first two timer interrupts
the host expects one scheduler heartbeat each second throughout the hold
interval. The default is 2 seconds and the maximum is 300. Keep G0 released
during reset.

The runner attempts a hard reset in `finally` through the open port and checks
slot, version and app count from the normal boot log. It issues no storage
commands. The host must stay connected. If USB stops responding, release G0,
reconnect the device and check the normal boot before another run. The
following command requests ROM identification and a hard reset only.

```sh
python3 targets/s3/run.py PORT --restore-only
```

For a test board already running this native flash build, use
`--expect-native` on either run or restore. It checks the USB startup
marker sent after two timer interrupts. It cannot verify an app count or
a system version. The USB transport has been exercised on an ADV. A rescue boot has its own marker
and is reported separately from a successful primary boot.

The [second stage](boot/loader/README.md) selects the rescue if the
primary fails validation or the same primary resets during its startup
trial. It also selects it after [three stops in a row](#errors-and-hangs).
`Rescue RAM` has the five built-in tools and no flash store.
Edits there last until reset. Power cycling tries the primary again.

## Drawing

[desktop.c](desktop.c) prepares a picture once: `render` does everything that
changes state and `s3_strip` then writes any 16 columns of it, as often as
asked. [show.c](show.c) composes them into two 4,352 byte strips and sends
each while it composes the next, through the [display driver](display.md). A
picture that fails is composed and sent again from the same state. The shell's
pictures and an app's come from a [stream](../../components/gfx/include/gfx/stream.h),
the small carousel from its 4-bit layer, and the other views are drawn once
per strip through a window of 16 columns. Only apps and `s3_launch` use a
whole 65,280 byte frame, so its memory is free for others when no app runs.
The rescue and the images without the DMA still draw a whole frame and send
it with `s3_panel_draw`.

Two things lie over any finished strip, whoever drew it: the
[badge](badge.c) of the keyboard layout for a second, and the
[banner](banner.h) with a sign, a title and a line for four. While the badge
shows, the banner waits underneath, as both use the top of the screen.

A [screenshot](shot.h) is the prepared picture without those two, composed by
the same code. Its memory is the two strips, which are idle between
pictures: a kilobyte for the [encoder](../../components/shot/include/shot/png.h),
one for the open file and eight rows of the picture. A frame of an app is read
where it lies. A screen of the system has no frame, so it is composed 17
times for its 135 rows, with a sum each time that shows whether it is still the
same picture. If not, the file starts again, at most five times. Each turn of the
scheduler composes once or writes about one sector of data, with the sectors
of the table that go with it, and the sound runs in between. Drawing, keys
and the counting views wait until the end.

The host previews compose every picture twice by strips, in another order and
piece size, and check it against the whole frame where there is one. They send
it over a model of the board too, with failed transfers.

## Memory and controls

The package build starts in the [SumiOS shell](home.c), the first time with
its setup. Choose a language, a time and a city. Press Enter without editing
the time to skip it. On later starts, press Esc when prompted under the bar to
open the [boot menu](guest/README.md#the-choice), or wait for the home screen. Press Enter to see
the apps, or type part of a name to find an app or a setting. In a build with Wi-Fi the [Store](svc/README.md#store) stands before
Settings and installs, updates and removes official apps. Games opens the two
cover images from the same packages. G0 returns from an app or a settings page
and does nothing on quiet home. In an unfinished setup it goes back to the
first step.

The small carousel is left for the rescue system, for builds without
packages and for a package build whose app partition is empty. The
[scripted sessions](boot/input.c) keep it too: they override
`s3_home_first` of [runtime.c](runtime.c). There **H** opens the shell, and
G0 on quiet home or in the setup goes back.

The shared [shell](../../components/shell/src) has seven clock faces,
Agenda, reminder cards, icon styles and a dim idle clock on the system
screens. This device reports the space available for app records and
checks the memory card when the page opens. The build without packages
omits network services, Weather and update channels. Look under `build/s3` for
`language.png`, `quiet.png`, `search.png`, `games.png`, `settings.png`
and `icons.png`.

The package build maps the shell, shared graphics code and read-only assets
from [verified flash pages](boot/loader/README.md). The shell borrows the
[inactive app's 64 KiB page](app_host.c) for pictures and a 4-bit white layer
(16,320 bytes). The small carousel keeps its layer in the same place. The
white layer persists between shell frames. Returning from a tool or app triggers
a full redraw because other views can overwrite the entire page. The RAM
and rescue paths keep the small font subset and [tile renderer](../../components/ui/src/tiles.c).

Resident code starts at 0x40380000, with data alias 0x3fc90000, in a window of
64 KiB, and data starts behind it at 0x3fca0000. A system with a RAM plan has a
window of 8 KiB, and its data starts where that ends, at 0x3fc92000. It has
16 KiB more for resident code at 0x40374000 (SRAM0), which the smaller
instruction cache leaves free. The plan gives the link these numbers, and the
loader takes the data's from the image, within
[bounds of its own](boot/loader/README.md#memory-while-loading). SRAM0 has the
instruction bus only, so it takes whole words and no constant that is read as
bytes. Its code travels in the mapped payload, behind the constants, and the
start copies it and reads each word back; a word that does not hold restarts
with stop 3. What runs before that, the vectors and the fault handler stay in
the window. When resident code no longer fits, the link stops and names the
section: take a function out of the hot group of
[resident.list](boot/resident.list) first, or move a group across its `@sram0`
line, or raise the window in [buffers.json](../../tools/ram/buffers.json) and
move the small static data and the stack behind it. The ROM
download build has 160 KiB of data ending at 0x3fcc8000. Cold boot can
[reuse the loader's memory](boot/loader/README.md) after the jump, up to
0x3fce7000. The data holds constants, zeroed BSS, a 64-byte guard on a
64-byte boundary and a 12 KiB downward-growing [stack](#stack). See `ram.map`
for the USB diagnostic.

The package build's large buffers lie where the [RAM plan](../../tools/ram/README.md)
puts them, also in the four ranges outside that window: 0x3fc88600 to
0x3fc90000, the ABI tables to 0x3fceee34 and 0x3fcf0000 to 0x3fcf8000, and
0x3fce7000 to the ABI word at 0x3fce9700. What is left of the window is the
small static data, the stack and the gaps of the plan. `python3 tools/ram/plan.py`
shows it, and the build stops if the link differs from
[buffers.json](../../tools/ram/buffers.json).

The last range needs a 32 KB data cache, so the system sets the caches
itself, first thing ([ram_start.c](ram_start.c)): 16 KB for instructions and
32 KB for data, 8 ways, 32-byte lines. Then it clears the planned buffers.
If the two sizes do not read back, it restarts with stop 2 before it touches
a new range: an update goes back to the other slot, and an accepted system
that stops so three times in a row opens the rescue. All of it runs from
internal RAM with the caches off, which the build checks on the linked image
([ramcheck.py](ramcheck.py)). The loader's code is unchanged.

A system that runs from flash keeps in internal RAM only what
[resident.list](boot/resident.list) names, each group with its reason: what runs
with the caches off, the vectors and the fault handler, what has a deadline, and
of the hot code what costs the most cache misses for its size. All other code,
and every constant, is in flash, so a new file costs no RAM. The build stops at
a name of the list that is not in the image. The function was renamed, or the
compiler put it into its only caller: then the caller takes its place, or, for
hot code, the name just goes.

The hot code was chosen by counting. One session in the emulator was replayed
through a model of the 16 KiB instruction cache, with the price of a miss
measured on a board: up to 973 cycles at 240 MHz. A picture takes 13.10 ms on
the wire and 8.47 ms to compose, so code that moves to flash may add at most
571 misses, or 2.3 ms, between two pictures. With 24 KiB of resident code the
worst was 220, with 20 KiB 385, with 16 KiB 595. 24 KiB was taken because
Bluetooth will need 6 to 7 KiB of it. Radio traffic while drawing was not
counted. Count again before the hot group changes much.

[ramcheck.py](ramcheck.py) checks every such image. It finds each function that
turns a cache off, adds the clock switch, the fault handler and the vectors, and
follows them. All they reach has to be resident and may not load an address in
flash. So nobody has to remember the list for this to hold: a function that is
missing from it stops the build.

The emulator keeps only bit 0 of the two cache registers, so there the check
passes and says nothing about the sizes. On a Cardputer ADV they read back and
the installed system starts. Of the emulator's sessions `session`, `ota`,
`transfer`, `hid` and `arena` use the plan, with 1,536 bytes of room for their
test data, `hid` 5,120 and `arena` 2,048 (`plan.py --room`), which moves the
stack, the service connection and the arena's start. `voice`, `vault`, `portal`, `card` and `recovery` do not link
the service objects, keep the old layout and do not cover the plan.
The RAM build requires the 40 MHz crystal of the ROM's download mode. A cold
boot [sets the CPU clock itself](clock.md) before anything counts cycles, then
the [speed of the flash](flash_speed.md). The rescue stays on the crystal. Delays and elapsed milliseconds use the
frequency that then runs.

The [scheduler](scheduler.c) runs callbacks cooperatively on the same
stack. It accounts for elapsed time before polling input every 4 ms.
One-shot tasks handle saves, sensor transactions, backlight and redraws. App callbacks
receive elapsed microseconds at millisecond resolution. Drawing can request
the next frame, an absolute deadline or a wait for input. The launcher schedules its next
animation frame after 16 ms. A late periodic task runs once and keeps its
original phase. Time includes rendering and flash operations, with fractional
milliseconds carried over across CCOUNT wrap. A long callback delays the
other tasks. There is no preemption. The synchronous SDK file calls can delay input
or audio, especially on a large card with no cached free space count.

Blocking service code can run on [fibers](fiber.h) with their own
stacks. A fiber parks at a wait and a scheduler callback resumes it.
The [service layer](svc/README.md) implements the network calls of the
apps on top. `make s3` compiles it for Xtensa, but no image links it yet.

When idle, both desktop builds [arm CCOMPARE1](idle.S) for the nearest deadline
and waits for CPU interrupt 15. Only this wait uses the local level 3
vector. Returning restores the vectors before any window spill or fill.
The RAM builds keep the ROM's vectors. The package build keeps its own table
for good, which also catches faults (see [errors and hangs](#errors-and-hangs)).

QR Codes starts in the centre of the carousel, and System in the package
build. The [keyboard](keys.md)
arrows move one place with wraparound. Enter opens the selection. G0 returns
home. Esc backs out one level. The [QR app](app.md) uses the SumiOS app
headers and runs the original editor and encoder.
Use Fn with arrows while typing. Notes keeps up to 512 ASCII characters
in RAM. Enter inserts a line break and Backspace removes a character.

Timer accepts minutes and seconds as four digits. Enter starts or pauses
either timer. R restores the countdown duration or clears the stopwatch.
Both run in the background. The stopwatch wraps at 100 minutes. System shows the
[panel](panel.md) configuration readback and keyboard initialization result.

In System press S for Settings. Select a row with Up or Down and change it
with Left, Right or Enter. Defaults are English, brightness 7/10 and a
one-minute screen timeout. The primary desktop also has a volume control
from 0 (muted) to 10, initially 5. The other languages are French, German,
Polish, Russian and Spanish. The [backlight](panel.md)
dims ten seconds before shutdown. The first key wakes a dark screen without
acting on the current selection. Choose Never to keep the display on.
See `settings-pl.png`, `flash-pl.png` and `rescue.png` in `build/s3`.

In the package build, press T in System to set [local time](civil.c). Use
Left or Right to choose one of 85 cities. Enter twelve digits in
`YYYYMMDDhhmm` order and press Enter. Valid years are 2026–2099. A skipped
spring hour is rejected. A repeated autumn hour uses its second occurrence.
Once set, leave the digits empty to switch city at the same instant.
Only the city survives reset. The launcher shows no hour until the next
manual setting. See `set-clock.png`, `world-clock.png` and `clock-card.png`.

The primary desktop samples [GPIO10](../../docs/hardware.md) every ten seconds.
The [ADC1 driver](battery.c) uses channel 9, 12 dB attenuation, the factory
eFuse block 2 trim and the 850 mV calibration point. The task disconnects
the ADC input between conversions and yields for 25 ms so the battery
divider can settle. It polls for completion after 1 ms and averages 16
valid samples. Leaving the pad selected across turns pulled the measured
voltage down on an ADV. The trims go over the on-chip
analogue register bus, which the [PHY's bus code](radio/phy/analog.h) drives.
The launcher shows the same battery icon and
[LiPo estimate](../../components/board/src/lipo.h).
Missing calibration, invalid readings and timeouts hide the icon. See
`battery.png` in `build/s3`. The [register model](tests/adc_model.h) supplies
a 65% reading during the QEMU keyboard test. Voltage accuracy still needs a comparison with a meter.
See the [S3 reference manual, chapter 39](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=1488).

The primary desktop uses the [speaker task](speaker.c) for timer alerts,
volume feedback, `os_tone` and `os_notes`. The [I2S0 driver](i2s.c) clocks the ES8311
at 44.1 kHz from the crystal. It keeps ten 256-sample blocks in internal
SRAM. The DMA controller returns each block to the producer before reuse.
A descriptor error or a stalled queue stops the sound, an I²C failure takes all power from the codec.
[`os_notes`](notes.c) renders up to eight [voices](voices.h). The queue is 58 ms
long, so a change renders the blocks again that the DMA has not come near. The
block in transfer and the one after it stay. Blocks with a tone, music or
speech in them are never changed. All of it is done before the app draws, and
a turn of the task fills every free block with notes, so pictures of up to
45 ms one after the other leave the sound whole. On a Cardputer ADV two or
three keys pressed at once hold the task for up to 44 ms, two pictures of Synth.
The codec uses GPIO43 for WS while running, so the UART0 TX pin is restored
on stop. The [codec sequences](../../components/board/src/es8311.h) set up
the ES8311. The amplifier is always on and hears the bias of the codec move and
the DAC go on or off, so the first sound or recording raises both, which takes
0.1 s, and then they stay. An app that opens or closes only starts and stops the
clock and the volume. When the screen has been dark for 30 s without a sound, the codec loses all power. After a restart
the system reads from the chip whether the bias still stands. See the [clock divider](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=1075)
and [DMA channel](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=379)
in the reference manual. The tests use register models. Check clock timing,
sample order, volume and shutdown on hardware before relying on playback.

### The arena

A large game gets one block of about 257 KiB (`arena` in the plan,
[arena.c](arena.c)), or 270 KiB in a build without Wi-Fi, whose size
`python3 tools/ram/plan.py` prints. It lies over
the memory of the music player, the service tasks, Wi-Fi and the app page. A
take, called once a scheduler turn, asks each owner to let go and hands the
block out only when all of them say that they have. After a second it gives up
and everything is as before, except that music has stopped. Music and the
network are off while it is taken. The DMA buffers are at fixed places below
it, in the range GDMA has read on the device. I2S has not been heard from
there.

An app gets it by asking with
[`OS_LARGE`](../../docs/reference/app.md#os_memory). `s3_app_opening` in
[app_host.c](app_host.c) is the one place where an app of the library starts,
and it opens a large one in the call that gets the arena. The order is always
the same: the library's work, the question about the app's servers, then the
take. The first two work in the page, which lies in the arena, so nothing
reads it once the take has begun. Until the app is open the last picture stays,
after 300 ms with "Opening…" in its place, and no key goes anywhere but Esc and
`G0`, which cancel. If the USB drive gets the card meanwhile, the launch ends.

An open app can go on as another table of its package with
[`os_become`](../../docs/reference/app.md#os_become), to have the network and the
arena in turns. The call checks the table as the launch checks the first one
(`s3_map_table` in [map.c](boot/catalog/map.c)): its address is one of the
package's constants, and its functions lie in the package's code. Then it only
notes the wish. `s3_launch_step`, which the loop calls once a turn when no call
of the app runs, closes the open table as if the app were left and goes on with
`s3_app_opening`. In between the package stays the open app's, so nobody asks
the owner again, the drive does not get the card, and a picture of Passwords
stays private. A table that gets no memory gives way to the one before it, in
the next turn. Nobody starts Wi-Fi after that by itself: the next request does,
on the channel of last time.

### Pictures from the second core

A picture takes 13.4 ms on the wire, and an emulator has 16.7 ms for a frame.
[send.c](send.c) lets CPU1 finish the transfer while CPU0 starts emulating
the next frame. The closed radio driver is off while an app holds the arena.
[core1.c](core1.c) keeps the two users of CPU1 apart.

**Direct display.** GBA calls [os_frame_acquire](../../sdk/include/sumios/app.h)
before touching the surface, including menus. Normally CPU0 sends two strips. CPU1
reads the rest directly while CPU0 runs the game and polls the keyboard.
If nothing touched the surface, an unobstructed frame stays on screen.

CPU0 queues lines of the next 240 × 160 picture with `os_frame_bgr555`.
CPU1 finishes reading the preceding picture before it scales these lines
into the same surface. Once the last two strips are in DMA buffers,
CPU1 can scale queued lines between polls, before the panel finishes
the transfer. The ring holds 30 entries in the space normally used for
the copy. While the previous surface is busy, CPU0 can pack up to eight
identical consecutive rows into one entry before publishing it. CPU1
scales the first row and repeats the filtered result for the remaining
output rows. The limit keeps G0 polling frequent.
The gap in the ring keeps the preceding source row readable,
so identical rows can reuse the previous horizontal pass. For a changed
line CPU1 expands each source colour once into scratch space. Both passes
keep the same five fractional bits as GBA's software scaler.

Each group of six or seven input rows starts with a row that only
initializes the horizontal filter. When fewer than seven slots remain
and CPU1 has finished reading the old picture, CPU0 scales a whole
group instead of waiting. It uses separate history and writes disjoint
output rows. CPU1 publishes the picture number as soon as both final
strips are in DMA buffers.

GBA in Auto checks `os_frame_ready` after VBlank. If CPU1 still needs
the old surface the game can advance without drawing. At least one in
five emulated frames still draws. If a plain picture still has
queued rows at presentation, CPU0 publishes the end of that picture in
the ring and lends the idle panel to CPU1. CPU1 scales up to this boundary,
opens the window and sends all the strips before consuming any rows from
the next picture. Overlays still need the finished surface on CPU0.

After an unobstructed frame the game can update just the middle
208 columns by streaming lines without acquiring the surface. Any direct
pixel access through acquire, a badge or a restart restores the full
240-column window. Without CPU1, GBA scales the picture itself.

**Copied display.** Other large apps can overwrite their frame immediately.
CPU0 composes the first ten of the 15 strips from the app's frame and sends them.
On the way it copies the other 80 columns, while it would only wait for a strip.
When the eighth has left and the last two are queued, it writes the number of the
picture into a word. CPU1 looks at that word every 50 µs, and the strip on the wire
takes 0.87 ms. It sends the rest out of the copy and writes the number into a word
of its own. In between SPI2, the panel, DMA channel 1, the strips, their queue and
the copy are CPU1's. CPU0 waits only if it has the next picture before that.

CPU1 runs from internal RAM with its caches shut, so CPU0 may write the flash
meanwhile. `ramcheck.py` follows it from `s3_send_entry`. CPU0 handles display
resets after errors.

For large emulators CPU1 starts before the first app callback. Between
pictures it [samples G0](g0.h) independently. CPU0 consumes a debounced
press once, even if a single call outlasts the whole tap. It still runs
the normal home and close paths. A button held at startup needs a release
first.

A forced restart requires two seconds of uninterrupted hold within the
same emulator callback, followed by a debounced release. CPU0 changes an
odd generation to even on return, before each card sector transfer and
before saving settings. It resumes with a new generation. CPU1 can claim
only the exact odd generation it observed. The atomic exchange lets either
the return or the reset proceed. CPU1 marks the restart as requested in
RTC memory and resets the digital core without running app code. There
is no final save on this path. If CPU1 is unavailable, the ordinary G0
poll and the hardware watchdog still work.

The copy lies in what the plan has free beside the arena (`send-high`, `send-low`),
so no app gets a smaller block. Its width follows from their size: another
4,352 bytes are another 16 columns and 0.87 ms.

CPU0 shows a picture itself, as before, when something lies over the app's frame,
such as the layout's badge, and on a board whose display works by the CPU's FIFO.
It takes the display back when

- the display reports an error: until the app closes,
- CPU1 faults or exceeds the 20 ms transfer limit (25 ms for direct display).
  It stays off until the next system start.

A line that begins with `D` says so on the UART. It has the reason (`S3_SEND_...`
in [send.h](send.h)), and for a fault the address, and the kind over the cause.
In the dark and before the app closes CPU1 goes into its reset.
A fault on CPU0 stops it first. `S3_SEND=0` in the environment builds an image
without all this.

    make build/host/test_s3_send        # with the display driver on a model board
    make build/host/test_s3_send_order  # the hand-over, its steps in any order
    make test-s3-send-code              # the copy and the turn as assembled, and their cycles

### IR Remote

The [Remote app](../../apps/remote/app.c) reads optional presets from
`/remote.txt`. A button press queues one NEC or Samsung32 command.
The [driver](ir.c) configures RMT channel 0 for a 1 MHz counter and a
nominal 38 kHz active-high carrier on GPIO44. It returns immediately.
The scheduler releases the pad on completion, error or a 100 ms timeout.
Closing Remote cancels any remaining transmission. See
[S3 reference manual, chapter 37](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=1431).

`python3 tests/device/ir_ram/run.py PORT` measures two internal frames
without enabling a pin. It refuses to start when any pin is already
routed to RMT0. An ADV reported 68,004 µs and 61,245 µs from the start
of each request through completion, including setup and polling.
These times cover the envelope. Optical carrier frequency, duty cycle
and range still need testing with a receiver.

### Voice notes

In the package build, press M in System. The [recorder](voice.c) scans
the root of the card for the highest numbered voice note. Press R to
start the microphone. After the half-second warm-up, Enter saves to the
next free number (starting at `/VOIC0001.WAV`). It saves automatically
after five minutes. Esc discards a pending recording. G0 discards it and
returns home. The display stays on while recording.

Press Enter when idle to hear the latest note. Enter pauses or resumes
and Esc stops. This player expects its own WAV format, 44.1 kHz mono
16-bit PCM in whole 256-sample blocks. The two directions share the same
DMA buffers. Alert playback waits for the microphone to shut down.
GPIO46 carries the left input slot. See [board wiring](../../docs/hardware.md#5-audio-es8311-codec-ns4150b-amplifier)
and the [I2S registers](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=1063).
The QEMU test uses digital silence. Real sample timing, analogue levels
and the effect of long SD writes still need a device check.

### Recorder and Tuner packages

[Recorder](../../apps/recorder/app.c) and [Tuner](../../apps/tuner/app.c)
share a [foreground PCM service](pcm.c) at 11,025 Hz. Recorder writes
`/recordings/S0001.wav` and subsequent numbers. Enter starts and stops,
Space pauses or resumes. A recording ends by itself with 128 KiB left on
the card, since a write that fails would lose all of it. Recorder looks at
the free space before the microphone starts and after each write. On a card
without a count of its free clusters the first look can take seconds, so a
picture says what goes on. Tuner requests microphone input when opened.
Tab switches between guitar and chromatic modes. Left and Right change
the reference pitch. Stop background playback before opening either
app. Closing an app releases its audio device.

The service averages groups of four input samples and repeats each
output sample four times. It accepts up to 512 samples per call.
The microphone and DAC share a DMA ring. One block lasts about 5.8 ms,
so several blocks can finish while the app draws a single frame. Each
turn of the foreground audio task processes the available blocks, up to
one full ring, which is 58 ms.

A memory card may stay busy for 250 ms, and nothing else runs while a file
call waits for it. So the [waits for the card](card/blocks.c) move finished
blocks into the queue of the package. Recorder's queue holds 4096 samples,
371 ms. It lies in the page above the app's memory for as long as the
microphone is on. If no 8 KiB are free there, the queue has 1024 samples,
93 ms. A full queue leaves the next blocks in the ring. When the ring is
full too, or a pause of 58 ms has no file call in it, the microphone goes
off. The queue stays until the app closes, so Recorder still writes what
is in it to the file. Tuner and Analyser want the newest sound: the ring
starts again with an empty queue, and the codec is left as it is. The same
holds for every package during the warm-up, when nothing is heard yet. A
codec that does not answer, 60 ms without a block, and a DMA link that
stops before all blocks of the ring are full remain errors. The built-in
voice notes have the ring alone.

Recorder waits for the previous playback chunk to enter that ring before
the next draw. Game Boy, NES, PICO-8 and Video also refill free DMA
blocks when queuing samples during a draw. The [SDK](../../sdk/include/sumios/devices.h) and the
built-in voice notes use different sample rates and file paths.

### Local playback

From System press M, then Tab to scan `/music`. The [player](playback.c)
lists up to 32 MP3 files in directory order, within the SDK's 4096-byte
list budget. Enter starts, pauses or resumes. Left and Right change
tracks. Up and Down seek by ten seconds. Esc or G0 leaves playback
running. The shared home controls can pause, resume and skip. M returns
to the active list from System. Space stops and clears it, R rescans
and Tab stops it to return to voice notes. Opening the package reader
also stops playback before it takes control of SPI3.

The player uses the [decoder](../../components/audio/src/mp3.c), a player
state machine, a resampler and an alert mixer. The scheduler splits opening, reading, decoding and resampling into
separate turns. A private read handle protects the playing file and
leaves four file slots per foreground app. The shell can keep the title
after an app closes. Pictures belonging to an unmapped app are dropped.
The queue uses static RAM, including 24 KiB for input (16 KiB in use
for the compact list) and 3072 mono output samples before the DMA ring.
Radio's streams come through the [network services](svc/README.md). A slow SD operation
can still stall the whole scheduler. Use a disposable test card.

### Temporary hardware checks

`python3 tests/device/services/ram.py PORT` builds and runs a separate
USB RAM diagnostic on an ADV. It checks the scheduler, keyboard controller,
ADC, BMI270, ES8311 register readback and both I2S DMA directions with
the analogue circuit powered down. The microSD check reads geometry only.
Use `--require-card` to fail on a missing FAT16 or FAT32 card. The probe
has no flash or SD writer. It resets and checks the installed system on
exit in the same way as the desktop RAM test.

### Motion

In the flash builds press Enter in System to see Motion. It displays the
three axes in thousandths of gravity about ten times a second. Esc returns
to System. The [BMI270 driver](../../components/board/src/bmi270.c) uploads
the Bosch program in 128 separate 64-byte writes. Leaving the view cancels
the remaining steps. Level in the package build uses the same sensor.
Enter sets or clears its zero point. Leaving the app saves its calibration. Fishing and Paint also request
the sensor. Paint reads it on G to set the neutral angle.

## Errors and hangs

The scheduler cannot take the CPU back from an app or a service that never
returns. The [guard](guard.h) uses the loader's hardware watchdog, timer
group 0, once the start is confirmed. The scheduler feeds it after each pass,
when every task that was due has returned. Nothing else does, except work
that reports a part it finished: each sector of the card and each page of
the library of apps.

| Step in one pass | Longest | Reports |
| --- | --- | --- |
| Erase of a store bank | 1.2 s by the flash's data sheet | no |
| RSA-3072 signature of a TLS client at 40 MHz | about 4 s, estimated | no |
| Counting the free space of a large card | over a minute, estimated | each sector |
| Vault key derivation, USB and card transfers, system installation | split over many passes | not needed |

The limit is 15 s without a pass or a report. Reports count for two minutes
in one pass, so an app that reads the card for ever is stopped as well.
At the limit the watchdog raises a non-maskable interrupt. Its handler notes
the address and resets the digital core. If the CPU cannot run it, the second
stage of the watchdog resets half a second later.

An exception, a double exception, `BREAK` or a store into the
[stack's guard](#stack) takes the same path at once.
[RTC slow memory](crash.h) keeps the record through the reset, because a
fault may come in the middle of a flash command and flash cannot be written
then. The next start of the same build takes it once, checks its CRC and
copies it to `!system/crash` in the store. Another build, a power-up or a
damaged record leaves nothing. An automatic restart opens home, not the app,
and says which app stopped. In System press E for the last error:

```text
snake 1.2.0
fault 28  task 2  123 s
pc 43001234 from 4037abcd
at 00000010 build 1a2b3c4d
0.1.0-alpha.7
```

The system's own stops are `stop`: 0 for a changed stack guard, 1 for the
panel, 2 for cache sizes that did not take, 3 for a word of SRAM0 that did not
hold.

The number after `fault` is the CPU's EXCCAUSE, after `break` and `stack` its
DEBUGCAUSE, `task` the place in the task
list of [runtime.c](runtime.c), `s` the time since the start. `pc` is unknown
(0) after a second-stage reset. `build` starts the SHA-256 of the resident
image. Opening the page also sends the text over USB serial. The record has
no stack or memory contents. An address outside the parts of the memory map
that the system uses is stored as 0, as it may be a piece of data.

| RTC slow memory | Use |
| --- | --- |
| 0x50000000, 40 bytes | The loader's trial record |
| 0x50000028, 4 bytes | The loader's count of stops |
| 0x5000002C, 4 bytes | Boot progress, then a single-use hint that the panel is lit |
| 0x50000040 | Test images only |
| 0x50000080, 108 bytes | The loader's handoff |
| 0x50000100, 188 bytes | The last crash and the current run |
| 0x500001C0, 40 bytes | [The clock](#the-clock-over-a-restart) |
| 0x50000200, 552 bytes | [A file on its way to another app](#a-file-for-another-app), cleared at every start |
| 0x50000440, 4,100 bytes | What an app keeps for its other table ([`os_become_with`](../../docs/reference/app.md#os_become_with)), cleared at every start |

The confirmed system's restarts are not failed trials: the pending flag is
already clear. An app that crashes is never opened by itself. For a system
that crashes on its own the loader counts the stops in a row and opens the
rescue at the third, which then says so. The count starts again after a minute
of running, a power-up, the reset button, a reset by the USB host and a restart
that the system wants, such as the factory reset. The
[loader](boot/loader/README.md#stops-in-a-row) has the exact rule.

Known gaps:

- The rescue cannot erase a stored value that makes the system stop. It has no
  flash driver. A system that stops for that reason within a minute can only be
  repaired over USB.
- The third stop in a row leaves no last error once the reset button is
  pressed. The two before it do, if the system got as far as its store.
- A system that stops more than a minute after each start never opens the rescue.

### Stack

The system, its apps and the scheduler's callbacks share one stack of
12,288 bytes. The packaged system watches the 64 bytes under it:

- The CPU's data watchpoint (DBREAK 0) covers them for stores. The first store
  stops the system before it lands, and the next start says `stack 4`.
- A pattern fills the 64 bytes. They are checked before a frame is drawn and in
  each turn of the scheduler's loop. A change stops the system with `stop 0`.

What is not caught:

- A frame that steps over all 64 bytes and stores nothing in them. It can
  overwrite the zeroed data below, and only its effect shows.
- A write by DMA.
- A store before the watch is set, early in the start.
- The stacks of [fibers](fiber.h), which are checked separately.

QEMU stops the CPU for good at a watched store, so an overflow looks like a hang
there. The loop that checks the pattern is what a run in QEMU can see, when a
store got past the watch or before it.

The deepest use is measured too. At the start the free stack is filled with
another pattern, up to 128 bytes below the running frame, and the lowest changed
word is the answer. The guard is not counted. A `K` line on the UART gives the
bytes in hex, then 0 after the first picture or 1 at the end of a QEMU session.
The [emulator's runner](boot/emulator/run.py) fails over 10,240 bytes and prints
the figure. The use before the fill is not measured, and only the paths that a
run takes are.

## The clock over a restart

[`rtc.c`](rtc.c) keeps the time in RTC slow memory together with the count of
the RTC timer, which goes on through every reset but a power-up. The record
has a checksum and a magic for its layout. It is renewed every ten seconds and
at once when the clock was set. The timer counts an RC oscillator of about
136 kHz that differs by per cents between chips, so the ten seconds between
two records also measure its rate against the crystal. The first measurement
takes one second after a power-up. A time set and lost to a reset before that
is not guessed. On a Cardputer ADV the oscillator ran at 144.6 kHz, and seven
resets over USB in a row left the clock within 0.2 s of the computer that had
set it.

A start takes the time from the record when the reset cause is one of the core
or the CPU: a restart by the system, a fault, a watchdog or the USB host. After
a power-up, a brown-out or another layout the clock is unset, and also when the
restart took longer than an hour, since the oscillator drifts with the
temperature. A factory reset keeps the time.

Before `@sumios-s3-running` the system sends one line over USB serial:
`C`, the reset cause, the measured period of a tick in us / 2^20 (0 for none)
and the time in UTC seconds (0 for none), all in hexadecimal. Two more, `M` and
`N`, say [how it reads the flash](flash_speed.md#what-a-start-says).

What such a clock counts for is in [the services' notes](svc/README.md#what-a-clock-proves).

## A file for another app

[`openwith.c`](openwith.c) hands a file from one app to another: `os_opener`,
`os_open_with` and `os_opened` of the SDK. The path, the app it is for and the
app that asked lie in RTC slow memory, as 552 bytes are too much for the RAM.
Unlike the records before it the note does not count after a restart:
`probe` clears it before the library starts. It is also cleared whenever home
is in front, so G0, a refusal and a wait that was given up end it. A lock keeps
the file for an app that has not asked for it yet, and forgets the way back.

The order of the apps, the rules for a path and the note itself are in
[`opener.c`](../../components/system/src/opener.c), which knows no hardware. The
apps come from the packages in flash and the shelf behind them, read in place,
as the library has no memory while an app is open.

## Factory reset

Settings → This device → Erase everything clears the settings volume:
preferences, values of apps, QR codes, notes, time played, usage of apps and
the last error. Everything that later builds keep in the store goes too. The
memory card, installed apps, both systems, their trial marks and the list of
official apps stay. Accounts of the
[services](svc/README.md) and passwords are files on the card, so they stay.

The store first commits a request in a bank of its own, then erases the other
banks and commits an empty snapshot that asks for the first start. A power cut
before the request leaves the old store whole. After it, the next start
finishes the reset before anything reads a value. A system on trial is kept
first, since the restart would count as its failure.

## Persistent data

The launcher shows `Flash` when the [native store](store.c) is available.
Notes saves up to 512 ASCII characters including newlines. Timer remembers
the last duration accepted with Enter and starts paused on boot. Stopwatch
and the elapsed portion of a countdown reset. QR saves up to sixteen codes
and captures its current screen or draft on close. Settings keeps the language
code, brightness, screen timeout, volume and city in a seven-byte record in
the `!system` namespace. Five-byte records default to volume 5. Both five-
and six-byte records default to Warsaw. A separate six-byte `!system/home`
record holds the launcher choice, setup completion, 24-hour format, face,
idle clock and icon style. Without it the first setup opens. An invalid one
counts as a finished setup and is replaced by one with the first looks. Where
the carousel is kept, both select the carousel.
The 56-byte `!system/lock` record is the [PIN](../../docs/architecture.md#the-pin).
Without it nothing locks. One that cannot be used locks the device until it is erased.
`!played` holds the seconds each game was open with the screen lit, written
once when the game closes.

Changes wait for 750 ms of inactivity, with a five-second limit during
continuous input. Returning home requests a save immediately. Wait for
`Saved` in Notes or `Flash` on the launcher before powering down. A failed
mount or write leaves the session usable in RAM and disables further flash
writes until reset. The launcher shows `RAM only`, Notes shows `Unsaved` and
`os_save` returns false. An app that finds no room as it closes cannot say so
itself, so the launcher does.
The USB diagnostics and demo show `RAM` and omit the flash driver.

**Data is unencrypted.** QR records and drafts can contain Wi-Fi passwords.
Earlier versions, including deleted records, can remain until a bank is reused
or everything is erased.

The [flash driver](flash.c) limits ROM operations to 0x10000–0x1ffff on the
native layout. It pauses and restores both caches around each operation.
This range coincides with the `settings` partition of 0.1.0-alpha.6. A foreign volume
such as existing NVS disables writes. Conversion is [offline](#convert-a-settings-backup).
The [USB installer](install.md) can convert a verified backup before its first erase.

The first 4 KiB sector holds the format signature. A blank volume stays
untouched until the first save. Five 12 KiB banks follow. Each snapshot
starts on a 256-byte boundary and contains a 16-byte header, 19 little-endian
lengths and the occupied bytes in key order. Snapshots without extra
package values retain the SKV1 format. SKV2 adds a sorted list of
16-byte app IDs, 16-byte keys, two-byte lengths and values of up to
1024 bytes each. App values share the remaining space after reserving
room for Notes, Timer and system preferences. Older builds skip SKV2 records and may restore
older settings. Writes append to a bank, then
rotate when it fills. Each payload page is checked by readback before the
header with generation, length and CRC32 is written last. Boot borrows the
first 12 KiB of the framebuffer to scan one bank at a time. A read failure
in any bank discards even a previously validated candidate, since the
unread bank might contain a later commit. A torn tail forces rotation on
the next save, preserving the previous commit.

Run `make test` for the [scheduler](tests/test_scheduler.c) and
[simulated NOR flash](tests/test_store.c) tests, including interrupted writes,
sector reuse, read errors and damaged records. The [QEMU tests](boot/README.md)
also reopen the same virtual flash across separate CPU boots.

### Convert a settings backup

Use a private working directory and an existing unencrypted 64 KiB copy of
the `settings` partition of 0.1.0-alpha.6 or older. Run these commands from the repository root,
substituting paths in your private directory.

```sh
python3 -BS tools/s3_settings.py /path/to/old.bin /path/to/new.bin
```

The [reader](../../tools/s3_settings.py) accepts healthy
[NVS v2 pages](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/storage/nvs_flash.html#internals).
It checks page, record and payload CRCs, resolves blob chunks by namespace,
key and index, and rejects damaged or ambiguous snapshots. It copies English
or Polish, brightness, timeout, volume, city, setup progress, clock format,
face, idle clock and icon style. Completed setup selects the shared home.
The offline shell falls back to the default face for weather.

Wi-Fi, Bluetooth, Portal and account namespaces are excluded. Append
`--app level` to include Level's saved values. Repeat the flag for other
launchable packages with saved data. Including `--app qr` may copy passwords.
App values are opaque, and an older app's format may differ. Missing selections,
invalid QR keys or values that exceed the space in one bank fail the conversion.

The portable writer encodes the first native snapshot using only Python.
Tests compare its entire output with the [firmware writer](../../tools/settings_image.c),
which commits on a blank NOR model, remounts and checks every value.
The output is a new, owner-only, **unencrypted** native settings image. Existing
files are never overwritten. Neither program connects to a device. Keep the
original backup to go back to 0.1.0-alpha.6. Do not write a native volume to a
device running it, since it can erase settings it does not recognize.

`make test-s3-host` checks conversion and rejection with synthetic backups.
`make test-s3-apps` also boots two writable QEMU disks. The old volume must
show `RAM only`, the converted one must open in Polish and both entire disks
must remain unchanged through the first timer interrupt checks.

For [scheduled recovery checks](../../tests/device/kv_ram/probe.c) on an
ADV, run `python3 tests/device/kv_ram/run.py PORT` with the same version
and app count options as the desktop. The test image links a 64 KiB NOR
model in RAM. The physical flash driver and the SD driver are absent.
The test crosses the 32-bit millisecond wrap, fills all five banks,
interrupts the sixth commit halfway through the header, recovers the fifth
snapshot and reuses the damaged bank for the seventh. It also checks
that a failed last-sector read leaves no tentative values visible.

## Cardputer ADV RAM checks

The current [service probe](../../tests/device/services/ram.c) also checks
that two separate RNG requests succeed and differ, resumes ADC sampling,
checks SHA-256 and AES-GCM against fixed vectors, and times one 64-round
key derivation batch. The third value of the `vault` row is the batch time
in microseconds at 40 MHz. No random bytes or keys are printed. Those
additional checks still need a device run.

One 40 MHz run of the five-tool diagnostic matched all 12 reference
frame checksums. The panel reported ID 8181b3 and MADCTL 6c. Its three
QR pixels read back as fcfcfc, 000000 and fcfcfc. Keyboard controller
initialization passed. This checks the controller and display memory.
Physical key presses and the visible image need a separate check.

| Host ready | Host first frame | Entry to first frame | One SPI frame |
| ---: | ---: | ---: | ---: |
| 2.895 ms | 301.967 ms | 12,064,703 cycles | 1,262,000 cycles |

Host times start at MEM_END. The runner observed the first two timer
interrupts and all 16 one-second scheduler heartbeats, then verified the
installed system after a hard reset. The separate snapshot test used
seven interrupt wakeups and completed in 0.80 seconds. The [USB
transfer test](transfer.md#tests) also ran with a virtual card on the ADV.
The [scheduler comparison](../../tests/device/bare_ram/README.md) and
[graphics and resampling checks](../../tests/device/core_ram/README.md)
also ran over USB. The ROM can leave watchdogs running after a USB reset.
RAM probes [feed them on progress](usb.h) and leave their deadlines and
reset actions intact. See the [S3 reference manual, chapter 13](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=678).

The [service probe](../../tests/device/services/ram.c) ran 158 scheduler
turns in 1,110 ms. The ADC averaged 2,274 counts with the power switch on
and USB connected. The estimated 3,950 mV and 70% have no independent
meter reading. The BMI270 returned three axes and the card reported a
FAT32 volume with 32 sectors per cluster. With the codec analogue circuit
off, TX and RX each completed 40 DMA blocks in 230.3 and 232.2 ms
respectively. This run neither tested audible output nor recorded audio.
The stack guard remained intact. No native firmware was installed.

## Historical Cardputer ADV measurements

These results cover the three-tile build at `b4aab42`.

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
unavailable for another version and app count check. The five-tool checks above used the single-reset path.
