# Architecture

How the system is put together. [targets/s3](../targets/s3/README.md) has the details of each part, and the [development plan](roadmap.md) says what is open.

## Foundation

SumiOS is written in C and runs on one core of the ESP32-S3, with no operating system underneath. The loader, the scheduler, the drivers, the file system, the flash store, the network stack, the renderer, the interface and the apps are our own. The Wi-Fi driver is not: it is [Espressif's](../targets/s3/vendor/README.md), closed, and runs on the second core. While a large game is open, that core sends a part of each picture instead. The system is built with a plain cross compiler, which also brings the compiler's arithmetic helpers and maths library. The low-level flash calls are in the chip's mask ROM.

## Layout

| Path | Contents |
| --- | --- |
| `targets/s3/` | Loader, start-up, scheduler, drivers, the runtime and its services |
| `components/board/` | Parts of the drivers: codec, keyboard map, motion sensor, battery curve |
| `components/gfx/` | Surfaces, drawing, text, layers and streaming; assembly for the hot loops |
| `components/audio/`, `components/player/` | Decoding and playing music, see [audio.md](audio.md) |
| `components/ui/` | System look: focus, lists, dialogs, text fields, motion |
| `components/shot/` | Screenshots as PNG files, a row at a time |
| `components/shell/` | First start, home, launcher, search and settings as one state machine, without the device |
| `components/system/` | The library of apps and other logic without hardware |
| `sdk/` | The app interface: the only headers an app may include |
| `apps/<name>/` | One folder per official app |
| `tools/` | Font and icon converters, desktop simulator, app packer |
| `tests/` | Tests that run on a computer and on a board |

`gfx` and `ui` compile on a computer as they are.

## One scheduler

The [scheduler](../targets/s3/scheduler.c) runs callbacks one after another on one stack of 12 KB. It polls the keyboard every 4 ms, and one-shot tasks handle drawing, saves, the sensor and the backlight. **There is no preemption.** A long callback delays everything else, so long work is split over many passes: reading a file, decoding sound, deriving a key. Network code that has to wait runs on [fibers](../targets/s3/fiber.h) with stacks of their own, which park at a wait. The tasks of the Wi-Fi driver do preempt each other, on the second core, and never the system.

When nothing is due the CPU sleeps until the next deadline.

A [guard](../targets/s3/guard.h) uses a hardware watchdog. After 15 s without a pass of the scheduler or a report of finished work it resets the chip. A crash or a changed stack guard does the same at once. The next start opens home, says which app stopped and keeps the address for **Settings → This device → Last error**. See [errors and hangs](../targets/s3/README.md#errors-and-hangs).

## Apps

The system contains the launcher, search, settings and a few built-in tools. Everything else is an app in a package of its own. [apps.md](apps.md) describes packages and sources.

- An app is a table of functions: open, close, key and draw. What it may call is in [`sdk/include/`](../sdk/include), and [the app](reference/app.md) says when each is called.
- Official apps use the same interface as everyone else's, with no shortcuts into the system. If the interface is not good enough for them, it gets fixed.
- Only one app is open at a time. Its mutable state lives in its screen layer, and it can use constants in flash.
- Work that has to outlive the app, such as music, belongs to the system.
- An app can leave a card on the home screen. It is plain data, and the system draws it and counts the time.
- Until apps run in their own memory, any app can reach the whole device. So the device starts official packages, and others only when the owner has turned them on and allowed the exact build, see [trust](apps.md#trust).

## Running installed apps

**Code runs from flash.** Every app is built for the same fixed addresses, and opening one maps its pages there: up to four pages of 64 KB. The same bytes are read as constants at `0x3D000000` and run as code at `0x43000000`. Calls into the system go through one table of functions whose place is written at a fixed address, so a system update can move everything else. These addresses are part of the app interface.

[`tools/apps/build.py`](../tools/apps/build.py) links an app for them and writes a package: the header from [`sdk/package.h`](../sdk/package.h), the icon, the constants and the code. Each function of the system is a stub of four instructions in the app that jumps through the table, and the packer checks every stub and every call.

## Apps on the card

The [library](../components/system/src/library.c) owns the 45 pages of 64 KB for apps. An app in the folder `/apps` on the card is copied there when it first opens. The system verifies every write and the header goes last, so a power cut leaves no half app. When flash is full, the app opened longest ago whose exact file is still on the card makes room. The last page holds the shelf, the index of `/apps`, so the launcher can list the card without reading it. [From the slot to the launcher](../targets/s3/card/README.md#from-the-slot-to-the-launcher) has the steps.

Pages that no app uses can hold [data of the open app](reference/flash.md) that is too large for its memory. They are lent until it closes, no app is installed meanwhile, and [nothing in them can pass for a package](../targets/s3/card/README.md#data-of-an-open-app).

Before an app starts, its pages are hashed and checked against the [list of official apps](versioning.md#the-list-of-official-apps), the table built into the system and the builds that the [owner allowed](../targets/s3/card/README.md#apps-from-outside-sumios). A file that would need the owner's word is hashed on the card, so nothing is copied before the answer.

## Memory

RAM is the scarcest thing on this device: 512 KB, with no way to add more. There is no general heap. Every large buffer has a place in the [RAM plan](../tools/ram/README.md), and two buffers share memory only if no mode has both alive. The build stops when the linked image differs from the plan.

System screens are black and white, so they keep 4 bits per pixel. Pictures go to the panel in strips of 16 columns while the next strip is composed, see [rendering.md](rendering.md). Only an open app uses a whole frame of 65,280 bytes. A large game can ask for [one block of about 257 KB](../targets/s3/README.md#the-arena), and music and the network are off while it has it. An app that needs both in turns has [two tables](reference/app.md#os_become) and goes on as the other one without being left.

## Sound

The I2S controller plays from a ring of ten blocks of 256 samples, about 58 ms. Tones, notes, the player and alerts go into that ring in mono. [audio.md](audio.md#player) describes the player.

## Flash

| From | Size | Contents |
| --- | --- | --- |
| `0x0` | | The [loader](../targets/s3/boot/loader/README.md) |
| `0x8000` | 4 KB | The partition table, for the tools and for another firmware |
| `0x9000`, `0xA000` | 4 KB each | One record for each slot: header, tried and accepted marks |
| `0xB000`, `0xD000` | 8 KB each | Two copies of the list of official apps |
| `0xF000` | 4 KB | Empty, or the record of [another firmware](../targets/s3/guest/README.md) |
| `0x10000` | 64 KB | The settings store |
| `0x20000` | 2,432 KB | System, slot A |
| `0x2A0000` | 128 KB | Rescue: the built-in tools, without the flash store |
| `0x2C0000` | 2,432 KB | System, slot B |
| `0x530000` | 2,880 KB | Apps |

Another firmware takes the place of slot B and, if it is long, the first pages of the apps. The running system is then in slot A.

The [settings store](../targets/s3/README.md#persistent-data) keeps a signature sector and five banks of 12 KB. Each save is a whole snapshot with its checksum, written so that the previous one survives an interrupted write. It is not encrypted.

## The PIN

[lock.c](../targets/s3/lock.c) keeps the PIN and its rules, [lock_view.c](../targets/s3/lock_view.c) draws it, and `dispatch_event` in [desktop.c](../targets/s3/desktop.c) gives it every key before the question about an app's hosts, the form of an account, a dialog or the open app. Only the system's own shortcuts come earlier, and they do nothing while the device is locked. `s3_locked()` tells the rest of the system, such as the Portal, which pairs no browser then.

The app in front stays open. Its frame stays in `pixels`, because the lock is composed through the 16-column `window` that the system's own views use, so the RAM plan has the window beside an app and a game too.

The record is 56 bytes under `!system/lock`: the format, when to lock, the wrong tries in a row, a zero, the rounds, a random salt of 16 bytes and 32 bytes of PBKDF2-HMAC-SHA256. A record of another size, format or range locks the device and only lets it be erased.

- The rounds are 40,000, worked 64 at a time between the other tasks. By the count of register accesses in [vault.c](../targets/s3/vault.c) that is about a quarter of a second at 240 MHz. It is an estimate, not a measurement.
- A try is counted in flash before it is checked, so cutting the power never takes one back. The right PIN sets the count to zero.
- The record is written whole when the PIN is set and only ever replaced by one of the same size, for which the store has room even when apps have filled it. If the flash itself fails, the count and the waits hold until the next start only, and the right PIN still opens: otherwise a worn flash would cost everything that is stored.
- The waits run on the time since the start, which setting the clock does not change. After a restart the whole wait begins again.
- A system from before the lock does not know the record and opens. So does one whose store cannot be read at all. It starts as without any settings and shows `RAM only`: no network, no pairing and nothing that apps stored is there to see, and nobody could tell a device that had a PIN from one that never did.

Behind it the notifications come in as always. The lock draws only [how many nobody has seen](#notifications), and a battery warning takes that line first. No banner lies over the lock and no screenshot is taken of it, nor of the same screen where Settings asks for a PIN.

## Notifications

An app calls [`os_notify`](reference/system.md#os_notify), the system `s3_notify`, and both end in [`components/inbox`](../components/inbox), which knows no screen, clock or flash. The twelve that came lie in RAM, 1,744 bytes with the switches, and are gone after a restart. Those that wait for their time, at most sixteen, have to outlive it, so they are only in the settings store: two records of at most 1,024 bytes under `!system`, `notices-1` and `notices-2`, and `notices` for the switches. They are written only when they change.

[`targets/s3/notify.c`](../targets/s3/notify.c) looks four times a second whether one is due and decides about the banner, the sound and the light. While a game, an emulator or the microphone is in use, or the device is [locked](#the-pin), it leaves only the entry. A timer that ends then rings and stands on the lock, and turning it off there marks its entry as seen.

## A file for another app

[`opens`](reference/app-json.md#opens) in an app's `app.json` goes into its package, and for a package that is only on the card into the shelf, the index in the last page of the apps partition. [`components/system/src/opener.c`](../components/system/src/opener.c) orders the apps for an ending. It also knows the project's apps from a table made at build time, so an app that is old or not installed can be offered too.

[`targets/s3/openwith.c`](../targets/s3/openwith.c) keeps the path, the app it is for and the one that asked in one note. After `key` the asking app closes, and the other one starts the way the launcher starts it, with the same questions and checks. The note is in memory that outlives a restart, only because a path does not fit elsewhere. It is cleared at every start, and whenever home is in front.

## System updates

The running system is never overwritten.

1. An update is a signed file on the microSD card. The system checks all of it before it writes, and writes only after you agree, to the slot that is not running.
2. The loader checks the image again, marks it as tried and starts it.
3. It is kept after 20 seconds in which the desktop has drawn, timer interrupts have arrived and the scheduler has run.
4. If it stops before that, the next start skips it, also after a power cut.

A system that was accepted and then stops three times in a row opens the rescue. [The update page](../targets/s3/update/README.md) has the format, and [the loader](../targets/s3/boot/loader/README.md#stops-in-a-row) the rule.

## Time and radios

The time comes from the internet when Wi-Fi joins a network, at most once a day, or from a paired page of the Portal. The owner can turn that off and set the clock by hand. It is shown for one of the cities in [`components/shell/src/cities.c`](../components/shell/src/cities.c), each with its offset and summer time rule. A restart keeps the time, a power cut does not. The city always stays.

Wi-Fi is on only while something needs it, and goes off 30 seconds after the last user is done. The radio code is Espressif's closed library, with the [parts around it](../targets/s3/vendor/README.md) that let it run without ESP-IDF. Saved networks, choosing one, DHCP, TCP, DNS and TLS are ours. The keys of a network are agreed by wpa_supplicant, on our cryptography.

Bluetooth LE makes the device a keyboard and mouse. Its controller is a closed library of Espressif too, and the host with pairing and the keys is [ours](../targets/s3/ble/README.md). The two radios share the modem and a part of the memory, so one runs at a time. [Wi-Fi](../targets/s3/wifi/README.md) and [Bluetooth LE](../targets/s3/ble/README.md) drivers of our own are in the tree and run only in tests.

## Simulator

`gfx`, `ui` and apps run in a desktop window with the same pixels as the device. The simulator also renders every system screen to an image, and the tests compare those with approved ones. Most interface work needs no device.
