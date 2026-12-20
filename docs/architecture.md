# Architecture

See the [development plan](roadmap.md) for current work and release checks.

## Foundation

The [native ESP32-S3 port](../targets/s3/README.md) has its own bootloader, cooperative scheduler, board drivers and flash store. Its [emulator tests](../targets/s3/boot/README.md) run independently of the release SDK. The rest of this page describes the release path.

The release firmware is written in C on ESP-IDF 6.1, Espressif's SDK. FreeRTOS, Wi-Fi, Bluetooth, TLS and the file system come from the SDK. The drivers for the board, the renderer, the interface and the apps are our own. There is no Arduino, M5Unified or LVGL.

## Layout

| Path | Contents |
| --- | --- |
| `main/` | Start-up only |
| `components/board/` | Drivers: panel, keyboard, audio, battery, microSD, infrared, motion sensor |
| `components/gfx/` | Surfaces, drawing, text, layers and streaming; assembly for the hot loops |
| `components/audio/` | Decoding music: MP3, see [audio.md](audio.md) |
| `components/ui/` | System look: focus, lists, dialogs, text fields, motion |
| `components/shell/` | First start, home, launcher, search and settings as one state machine, without the device |
| `components/system/` | App lifecycle, input, settings, storage, network, power, updates |
| `sdk/` | The app interface: the only headers an app may include |
| `apps/<name>/` | One folder per official app |
| `tools/` | Font and icon converters, desktop simulator, app packer |
| `tests/` | Tests that run on a computer |

`gfx` and `ui` do not include SDK headers from Espressif, so they also compile on a computer.

## Apps

The system contains the launcher, search, settings and the store. Everything else is an app, installed separately. [apps.md](apps.md) describes packages and sources.

- An app is a table of functions: open, close, key and draw. What it may call is in [`sdk/include/`](../sdk/include), and [apps.md](apps.md#writing-an-app) shows how it fits together.
- Official apps use the same interface as everyone else's, with no shortcuts into the system. If the interface is not good enough for them, it gets fixed.
- The loader reserves memory when an app opens. Only the screen layer can pass directly to the next app. All mutable app state lives there. The app can also use constants in flash.
- An app owns the screen and may use any colour. System dialogs appear on a separate layer above it.
- Work that has to outlive the app, such as music playback, belongs to a system service.
- An app can leave a live card on the home screen. It is plain data: a picture, two lines, one or two hues, and a start and end time. The system draws it and counts the time, so a timer or a rain warning needs no running app. The card disappears at its end time.
- Opening an app never restarts the device. Opening one in flash writes nothing. One that is only on the card is copied to flash first, see [Apps on the card](#apps-on-the-card).

App code runs in its own task below input in priority, so a stuck app cannot block the keyboard. Holding G0 always gets back to the launcher. If the app does not respond, the system offers to close it, and if it stays stuck inside the system for another 5 s the device restarts to get there.

## Running installed apps

The loader owns the app's memory. Closing to the launcher or forcing an app to stop releases every block. The system closes handles and stops per-app services. A background player has its own lifetime, described in [Audio](audio.md).

**Switching with G0.** When the strip opens another app directly, the screen task can pass the previous screen layer to the next app. Returning that 65,280-byte block to the heap first can make it unavailable. For example, with 16 size classes per power of two, ESP-IDF's TLSF allocator reports only 63,488 allocatable bytes for an isolated free block of that size.

The old app's task ends and its saved values are flushed before its memory changes hands. If the layer shares a block with other data, the loader shrinks the block to the layer and checks its alignment. It clears the layer before the next app runs. If the remaining allocations fail, the loader releases the layer and tries a normal start. A cancelled switch, a refused app or a copy from the card releases the layer too. The system keeps no spare layer.

**Normal start.** The loader first tries to place the whole allocation at the far end of a free region so small persistent allocations can use the near end without splitting the space left when the app closes. If shrinking the temporary reservation fails, it releases the original reservation. If a concurrent allocation takes the remaining space, the loader releases the reservation and retries without it.

The device has no extra RAM. Espressif's figures minus the display leave 90 KB with default Wi-Fi buffers and about 180 KB with the smallest ones, before the system's own needs. Code therefore has to run directly from flash, as the system's own code does.

**Every app is built for the same fixed addresses.** Only one app is open at a time, so they can all use one window for code and constants.

1. Opening an app maps its flash pages into the code window. An app in flash is not copied, and nothing is written.
2. Its stack and the memory for its state are allocated when it opens and returned when it closes.
3. Calls into the system go through one table of functions. Where it is is written at a fixed address, so a system update can move everything else.

These addresses are part of the app interface, so an installed app never has to be rebuilt or relocated. Flash is mapped in pages of 64 KB, which gives room for 11 to 44 apps.

We found no firmware that ships this on the ESP32-S3, so it was tested on the device before anything depends on it, with code at `0x43000000`, its constants at `0x3D000000` and 16 KB of global variables at a fixed place in RAM. Everything worked ([hardware.md](hardware.md#10-measured-on-a-device)): the test app uses its strings, constants and variables, calls the system and is called by it, and runs exactly as fast as the same code inside the system. A stuck app was stopped 50 times out of 50 without losing a byte of memory, and a crash names the line in the app.

The window for global variables worked too, but apps do without it. It would take 16 KB from the system at all times, for something a structure in the app's own memory does as well.

The test is [`tests/device/window`](../tests/device/window). Three rules follow from it:

- **Mapping an app clears the cache for its constants.** The SDK does that only for code. Without it, an updated app still saw a fifth of the old version.
- **Flash is erased in small steps.** Nothing that runs from flash moves meanwhile, on either core: 16 ms for 4 KB, 43 ms for 64 KB.
- **An app may compute for at most 3 s without a pause.** Then the system asks whether to close it.

**Stopping an app.** Every call into the system marks the app as being inside it. A stuck app is stopped only while it is outside, because then it cannot hold anything the system needs. If it is inside, it stops at the end of that call. Only a call that takes longer than 5 s restarts the device. The system keeps a list of the files, timers and connections an app has opened and closes them when it ends.

**How it is built.** [`tools/apps/build.py`](../tools/apps/build.py) links an app for these addresses and writes a package: the header from [`sdk/package.h`](../sdk/package.h), the icon, the constants and the code, one image of at most four pages.

- Each function of the system is a stub of four instructions in the app that jumps through the table. The packer checks every stub and every call. A call through it costs 34 to 36 cycles more than a direct one.
- The whole `apps` partition stays mapped for reading, so the launcher reads names and icons straight from flash. That takes 45 of the cache's 512 page entries, and the code window 4 more. There is no list of installed apps: a package's first word is written last, so a cut-off install is never found, and of two versions of the same app the newer one stays.
- ESP-IDF refuses to map flash that is already mapped somewhere else. Opening an app therefore unmaps the read view, maps the window and maps the view again at the same address, marked as shared. It takes part of the 0.5 ms an app needs to start.
- An app needs a 65,280-byte screen layer, a 12 KB stack, 2 KB for saved values and up to 48 KB of app data. If one block does not fit, the loader allocates the screen layer separately, then tries the rest together or in separate blocks, largest first. Each region stays contiguous and aligned to 16 bytes. If any allocation fails on the last attempt, the loader releases everything before the dialog shows the total needed and the largest free block. Saved values go to the settings partition when the app has been quiet for 100 ms, and when it closes.
- `open`, `key` and `draw` may take 3 s, `close` 1 s. Then a dialog offers to wait or to close the app. An app that crashes restarts the device, and the system offers to reopen it. Which app was open survives the restart in RTC memory, with a checksum.
- `os_card` copies the card for the screen task, which takes it between calls. A picture stays only if it is a constant of the app, read in the view of its package. Home keeps four cards and the list that plays, newest first, and forgets them on a restart. Their pictures are drawn into memory that the screen task allocates only while they show: 38,400 bytes on home, 20,744 with the strip over an app.

## Apps on the card

Code runs only from flash, so an app in the folder `/apps` on the card is copied into the apps partition when it opens, and runs from there like an installed one. [`components/system/src/library.c`](../components/system/src/library.c) decides what is copied and what makes room, and is tested on a computer with a model of flash and the card. [apps.md](apps.md#apps-on-the-card) says what the user sees.

The store worker streams a new download to a temporary file in `/apps` when a card is present. It verifies the file on the same card before renaming it. Without a card a new installation uses free flash pages. An update stays on its original medium.

**When the card library writes flash.** The screen task works while no app is open, the store has finished writing the package and no system update reads the card.

- Opening an app that is only on the card, or whose file there is a newer version or another build of the one in flash. The package goes into free pages, or into pages of apps that make room.
- After a successful store update or removal on the card, the screen task retires a cached copy matching the old id, size and CRC. It discards any earlier folder scan and requests a fresh one.
- Reading the folder, when it changed since the last look: the shelf in the last page is made again. The folder is read after the first frame at start, and once the launcher or search has slid in: at most every 10 s while no card was there, otherwise at most once a minute. The card is read on a task of its own, the look task on core 0 (priority 3), which lives only for the look: it mounts the card, lists the folder and, only if the folder changed, reads the new and changed files, known by their name, size and time, 16 at most and 8 KB of their entries in one look: the rest come in the next ones, a frame apart. The screen task then makes the shelf again from what it found with flash alone, and does nothing at all when the folder is as it was. Opening an app from the card waits for a look that runs and reads them all first. A file that cannot be read is tried again at the next look; a file that is not a package is remembered by its name and not read again. The log says how long each look took on the screen task and on its own.
- Once after an update from a system older than the shelf, if an app lies in the last page: it is copied to free pages first, and the shelf waits until there are some.
- When which apps were opened last changed: 64 bytes in the settings partition, after the app closes, so that opening an app from flash never waits for it. A copy or a look at the folder stores them as it ends.

**Game covers.** A frame takes covers straight from flash. For a game on the card, the screen shows the icon while a task on core 0 reads the cover into its own buffer. Only one read runs at a time. If the selection moves, only the last choice is read next. The screen copies the result only if the list and the chosen game still match. A folder scan uses the same file handles, so it waits for the read to end.

**Why that is safe.**

- A copy uses the same checks as a store download to flash. Each 4 KB sector is erased just before it is written, the checksum is compared with what flash then holds, and the first word goes last. A power cut leaves pages without a first word, which count as free. The version in flash stays until the copy is whole.
- A file with a package's first word at a later page boundary is refused, so a cut copy never leaves a package that is found inside it.
- Only an app whose exact package is on the card may make room, the one opened longest ago first. Just before it goes, the system reads the file again and compares it byte for byte with flash. The rule applies equally to manual copies and store packages on the card. A package that exists only in flash stays.
- A shelf that was cut off or damaged counts as empty and is made again from the folder.
- The library closes only the files it opened, so an update read from the card goes on.

## Memory

RAM is the scarcest thing on this device: 512 KB, with no way to add more. With Wi-Fi running and default settings, Espressif measures 184 KB left. Flash is less tight.

**Budgets.** Every component has a limit for RAM and flash, kept in one file. For RAM the largest free block counts as well as the total, because Wi-Fi and Bluetooth need a large one to start. A build that exceeds one fails, and every change shows what it added or saved.

**Store pages.** The device streams up to 4 MiB of index data per request and counts valid offers with a 32-bit counter. Skipped entries use the same validation as the selected page without an extra offer buffer. A page holds at most 16 offers. A Portal request for one id keeps a single offer from the official index and rejects duplicate matches. A new list gets a new token so an old install or removal cannot target the same row of a different list.

On ESP32-S3 each offer uses 864 bytes including its icon, plus 32 bytes for card state. A full window uses 14,336 bytes and a Portal selection 896 bytes. The worker uses another 800 bytes for parsing. These sizes exclude the task stack, allocator overhead and network buffers. The store releases the previous window before requesting the next and tries to shrink the final partial page after parsing.

**System screens are cheap.** They are black and white, so they need 4 bits per pixel instead of 16. Together with the transfer buffers that is 29 KB, against 94 KB with an app in front. The store and system updates are system screens, so the memory is free exactly when a secure connection needs it.

**Memory during playback and drawing.** The system reserves the buffers that drawing, input and sound mixing need before those operations start. Opening an app or starting a stream can still require new allocations.

**What the chip already contains.** Its ROM has a JPEG decoder and a decompressor. They cost no flash.

**Our own code where it pays.** Fonts, icons, images, JSON, audio decoding and everything that draws are written for this device. Files are read as a stream and never loaded whole. All text sizes of the system with 341 characters each, the clock digits and the 32 icons take 128 KB of flash. Packed they would take 102 KB, but then a full list takes longer to draw than a frame lasts.

**Assembly for speed, not for size.** It is used in loops that run for every pixel or sample: transposing and blending, filling, scaling, mixing audio. Each has a C version first, a measurement that shows the gain, and a test that compares the two.

**Playback memory.** A list can keep playing after its app closes. The player uses 22,448 bytes, a 7 KiB task stack and a separate 32 KiB ring buffer. If memory is tight, it can use a 16 KiB ring instead. The player releases the ring between retries, after a stream has been paused for ten seconds and when playback ends. Stopping also releases the player and its task. See the [audio memory estimates](audio.md#player).

**What stays from the SDK.** Wi-Fi and Bluetooth, because the radio libraries are closed, and cryptography, because home-made cryptography is a security hole. Both are trimmed through configuration.

## Radios

**Both radios are off until something needs them.** The status bar shows an icon only while one is on. The switches in Settings say whether it may be used at all.

**Nobody turns a radio on.** A part of the system or an app asks for what it wants, such as a file from the internet or a keyboard for a computer. The radio comes on with the first request and goes off 30 s after the last one, so that opening the store twice does not connect twice. Turning Wi-Fi on takes 5 ms and 28 KB, Bluetooth 12 ms and 55 KB, and all of it comes back ([measured](hardware.md#10-measured-on-a-device)). The wait is for the connection, not for the radio, so the device remembers the channel and the address of the last network and tries them before it scans.

**Wi-Fi** is for the store, updates, the time and apps that fetch something. It knows up to eight networks and takes the strongest. Once a day, while the device is in use, it connects on its own to set the clock and to look for a system update. After the battery was empty the clock is unknown, so then it connects at the start.

**Bluetooth** is for being a keyboard, a mouse or a remote for another device. The chip has Bluetooth LE only, so ordinary Bluetooth headphones and speakers cannot work. The radio is on while the app that uses it is open, and while pairing. Pairing needs the code from the screen, and up to four devices are remembered.

**Time.** The clock keeps UTC. The zone is one of 85 cities, each with its offset and summer time rule, in [`components/shell/src/cities.c`](../components/shell/src/cities.c). A local time that is skipped when clocks go forward is read as an hour earlier, and one that comes twice as the second. Without Wi-Fi the time is set by hand in Settings.

**Passwords and keys are stored readable.** Encrypting them would need a permanent change to the chip, which SumiOS never makes. Every app can read them, see [apps.md](apps.md).

**Memory decides.** A radio starts only if its memory and a reserve are free. If not, the request fails and the app can say so. Nothing that is already running stops.

**How it is built.** One task on core 0 owns both radios, in [`components/radio`](../components/radio). Everything else makes requests, which return at once, and copies the facts it shows, such as the state, the networks in reach and the paired devices. What Wi-Fi does next is decided by a state machine that knows nothing of the radio and is tested on a computer.

- Connecting tries the last channel and address first, then searches and takes the strongest known network. A network in reach is never tried unless the owner entered it on the device, and a known network with a password is never joined without one.
- A new network is kept once it has an address. The list is kept with the last connected first, so a ninth network replaces the one used longest ago. Connecting to a known network and forgetting one go by its name, so a request made from an old copy of the list still reaches the right network.
- Joining a new network can be stopped while it is under way. Nothing is stored, and a known network is then used as usual.
- Passwords are stored on the device unencrypted, so someone with the device in hand and a cable can read them.
- The clock is UTC. It is set at most once a day per connection, at the start when it is unknown, and on request, from `pool.ntp.org`. After the first setting of the day the radio task calls a function given to `radio_start`, which must return at once. Downloads, such as a check for updates, run in the caller's own task.
- Downloads go over HTTPS with the certificates of the common authorities, follow redirects only to HTTPS, and send no name of the device. DHCP gets no host name either.
- The network stack, its event loop and the driver's locks are made when the device starts, and stay. Made later, while an app is open, they split the free memory, and the largest block stayed 94 KB smaller after the app had closed ([measured](hardware.md#102-wi-fi-and-bluetooth-through-componentsradio)).
- Linking both radios costs 57 KB of free memory, 9 KB of it our own, and they give back everything they take 50 times out of 50.
- Bonds with other devices are kept in the settings partition by SumiOS itself, because NimBLE's own storage needs a partition of its own. A device can only type once it has been paired with the code from the screen. While not pairing, a device that is not bonded is disconnected as soon as it connects, and nothing the other side does can add, replace or delete a bond. With 4 bonds stored, pairing is refused with `RADIO_FULL` until one is forgotten. The other device's name is not known: that would need the role of a central, which costs memory and flash for one word.

## Sound

**One task owns the sound chip.** It plays the tones of apps over the music of the list that plays, in mono, and switches the chip off after a second of silence. A list that plays has a second task, which reads the file or the stream and hands the bytes over through a ring. Apps and home make requests that return at once, and home copies the facts it shows, like those of the radios. Nothing plays by itself, not after a restart and not when an app opens. [audio.md](audio.md#player) has the details.

## Flash

| Region | Size | Contents |
| --- | --- | --- |
| Start choice | 8 KB | Which system starts, and whether it is on trial |
| Settings | 64 KB | Key-value storage |
| System A | 2.5 MB | One of them runs, the other receives updates |
| System B | 2.5 MB | |
| Crash log | 64 KB | Last crash |
| Apps | 2.8 MB | Installed apps, 45 pages of 64 KB, the last for the apps on the card |

**Why 2.5 MB.** In 0.1.0-alpha.2 the system filled 72% of a 2 MB slot, and system updates and the store were still to come. 2.5 MB leaves it about 1 MB to grow, and the apps keep 44 pages, four times what the official apps take. The build fails when the system outgrows its slot.

**The sizes are final** from 0.1.0-alpha.3, the first version that updates itself. An update writes only the other slot, never the table, because a cut-off write of the table would leave a device that does not start. A device with an older version is flashed in full once.

## System updates

The running system is never overwritten.

1. An update comes from the project's repository or from a file on the microSD card. Both are signed, and the device checks the signature before it reads anything else.
2. It is written to the slot that is not running.
3. The device restarts into it once, on trial.
4. The update is kept when the home screen has drawn its first frame and the system is still running 20 seconds later, after what starts late, such as the card, Wi-Fi and sound. A restart the system asks for itself waits until then.
5. If it crashes, hangs or loses power before that, the next start returns to the previous system. A watchdog turns a hang into a restart, and a system that shows nothing for 20 seconds gives up by itself.

The start-up code treats a lost battery like a crash. The previous system can tell them apart by the reason for the restart, so it may try an interrupted update once more.

Wi-Fi and the store are not part of the trial, because a missing network must not undo a good update.

The system can download its own updates from GitHub, apps are only updated on request. When that happens and what a version number promises is in [versioning.md](versioning.md).

The code is in three parts. [`components/update`](../components/update) reads the list and the update file, decides what to offer and writes an image to the free slot, all of it tested on a computer. `components/system/src/update.c` gives it flash, the card, the network and the keys, and runs one job at a time in a task of its own. `components/system/src/slots.c` runs the trial. The update page in the shell only shows facts and asks.

## Tasks

| Core 1 | Core 0 |
| --- | --- |
| Input, sending frames, drawing and app code | Wi-Fi, Bluetooth, TLS, audio, storage |

Input comes from the keyboard controller's interrupt. A slow poll backs it up, because the interrupt alone has been seen to stall. Tasks sleep until they have something to do.

On core 0 the sound task (priority 6) runs above the stream task of a list (5), and both above the radio task (4) and a look at the apps on the card (3). The drivers of Wi-Fi and the network run above all three. On core 1 the screen task (5) runs above the app (4).

**The screen dims and goes dark by itself.** The backlight drops to a quarter 10 s before the time chosen in Settings and goes off at that time. A game gets twice as long, and the app in front keeps the screen on while its list plays or its card counts, with the time starting again when that ends. The key that lights a dark screen does nothing else, from its press to its release; the rules are in `components/system/src/awake.c`, tested on a computer.

## Simulator

`gfx`, `ui` and apps run in a desktop window with the same pixels as the device. The simulator also renders every system screen to an image, and the tests compare those with approved ones. Most interface work needs no device.

Assembly is compared with its C version in Espressif's emulator, which knows most of the chip's vector instructions. It has no display and no keyboard, and its timing means nothing, so speed is measured only on the device.

## Order of work

1. **Skeleton.** Done. The firmware builds, starts and logs over USB, with both system slots and rollback in place. Every push is built automatically.
2. **Two experiments.** Done. The panel measurements in [rendering.md](rendering.md), and running code from the app region.
3. **Drawing.** Primitives, text, simulator, image tests.
4. **Interface.** Keyboard, focus, lists, dialogs, motion.
5. **System screens.** Boot, home, launcher, search.
6. **Services.** microSD, settings, Wi-Fi, time, sleep.
7. **First apps.** Files and Notes, installed from microSD as packages.
8. **Store.** Sources on GitHub, installing and updating over Wi-Fi, system updates from releases.
