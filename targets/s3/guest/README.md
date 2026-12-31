# Another firmware beside SumiOS

SumiOS can keep one other firmware for the ESP32-S3, the guest, in flash and start it when the owner asks. SumiOS is the default after power-up, a press of the reset button or a reset by the USB host. SumiOS handles the guest after the loader has checked SumiOS itself.

How the owner uses it is in [Another firmware](../../../docs/owner/firmware.md). Here are the reader of the file, the plan of its place, the write, the way back, the start and the choice.

## Where it lies

| Address | With a guest |
|---|---|
| `0x8000` | The guest's partition table. The one from before is kept in the record's sector |
| `0xA000` | Erased: there is no system B |
| `0xF000` | The [record](record.h): name, size, SHA-256, the end of its room |
| `0x2C0000` | The application, then its data partitions |
| `0x530000` | The first pages of the library, as many as the guest needs |

SumiOS has to run from slot A. If it runs from B, [move.h](move.h) copies it to A under the same signed header, and the next start tries that copy as it tries an update. The rescue, the settings and at least eight pages for apps stay. System updates write slot B, so [flash.c](../flash.c) refuses them while a guest is there.

An app in the pages that the library gives up goes if its exact file is on the card. One that is nowhere else moves to later pages. If there is no room for it, `s3_apps_yield` says how many would be lost and takes nothing, unless the owner agrees.

## What it takes

A file is either an application alone or a whole flash image with a partition table at `0x8000`. [file.c](file.c) reads it once without writing and checks the chip, every length and address, the checksum and the SHA-256. An image without its SHA-256, an encrypted one, and one whose segments lie where the start needs memory are refused.

From the table it takes the `factory` application, or the lowest `ota` one, or `test`. The new table has that one application as `factory`. The settings partition has at least 20 KB. A partition that the file fills keeps its size and its bytes. Empty file systems share what is left. `otadata` and `coredump` are left out.

The file is then read a second time and written. The table goes last but one and the record last, so after a power cut at any point there is either no guest or a whole one. `guest_tidy` puts the old table back at the next start.

## The start

1. The [early boot menu](../boot/loader/README.md#early-boot-menu) passes `PICK_GUEST` directly in RAM. Starting from the running system instead calls `s3_guest_open`, which leaves a word in `RTC_CNTL_STORE0_REG` and restarts.
2. The verified primary reads the choice in [enter.c](enter.c) before starting the desktop or services. A fresh choice takes precedence over a restart request.
3. It counts the start, tells the loader's counter that the restart was wanted, stops the watchdogs and jumps to the stage.
4. The [stage](stage.c) lies at `0x403D0000`, above all memory that ESP-IDF gives an application. It checks the record and the image's headers again, loads the RAM segments, maps constants and code, and calls the application on the stack that ESP-IDF's own second stage leaves.

The RTC word has two uses, the request and the mark that a guest runs. After a restart by software, a watchdog or deep sleep the same way starts the guest again. A run shorter than about half a minute counts as a failed start, and the third in a row ends in SumiOS. `s3_guest_back` says why.

`RTC_CNTL_STORE0_REG` is the one that Espressif's `rom/rtc.h` lists as reserved. The other seven have a use there.

## The choice

[The loader](../boot/loader/menu.c) offers Esc for 1.5 seconds, even before a first file appears in `/firmware`. Enter or G0 continues to the desktop. With a guest in flash or a file seen on the last scan the shortcut lasts two seconds and all three keys open the menu. Esc there, or ten seconds of inactivity, continues to SumiOS. The menu shows a guest only in slot A with a valid record. Esc during the 950 ms before handoff cancels that start. A running guest restarting itself has no extra wait.

[window.c](window.c) consumes the choice once. Settings and Files open their real pages, with Esc back to the menu. A PIN delays the menu until unlock. Setup, trial updates and reports of a stopped guest still take priority. With an older loader or a zero word, [choose.c](choose.c) and the system's own shortcut handle the choice as before. Keyboard events are drained before passing control to the shell.

[page.c](page.c) does the work behind the page that [the shell draws](../../../components/shell/src/guest.c): the folder, both readings of the file, the move to slot A, the removal and the start. It works in the part of the app page that holds the shell's pictures, so it has no memory of its own. Nothing is erased before the owner's last yes. The settings say what goes on, so the next start can tell of a copy that was cut, or go on after the move.

A step erases one sector or reads 16 KB, but for four that run whole behind a picture:

| Step | Erases at most | Typical, worst |
|---|---|---|
| Apps give up their pages | 128 sectors, in the eight pages that stay | 6.6 s, 57 s and the reading of the card |
| The install begins, over another guest | 3 | 0.2 s, 1.4 s |
| The install ends | 1 | 0.1 s, 0.5 s |
| The removal | 2 | 0.2 s, 1 s |

The times are counted from 45 ms and 400 ms for a sector and 0.4 ms and 3 ms for a page of 256 bytes. The watchdog waits 15 s, or 8 s until the start is confirmed. The first step feeds it after every 4 KB, the others need not. Before it the settings are saved, three sectors at most, 0.2 s or 1.4 s.

`s3_guest_locked` in [system.h](system.h) says that it is still asked: until then the choice does not open and nothing is copied, removed or started. The device does not lock while a file is copied, but right after it.

## Limits

- The guest can read and write all of flash, the saved Wi-Fi passwords included, and everything on the card. This is no sandbox.
- It sees one application partition, so its own update over the air fails.
- Data that it keeps in the first 256 bytes of slow RTC memory is lost in deep sleep: the loader uses them.
- Flash runs in the mode the ROM set up, DIO. A guest built for QIO that relies on its own second stage for it reads flash more slowly.

## Tests

`make build/host/test_s3_guest && build/host/test_s3_guest` makes its own images. It breaks their fields one by one and at random, cuts the power at every change of flash during the write and the removal, and goes through the decision at the start. `make test-s3-guest` starts a small guest ([qemu](qemu/)) in the emulator, through the real loader and with the product's flash code. The guest checks what it finds: its memory, its mapped pages and the unmapped ones, both caches, interrupts, the watchdogs and the second core. Then it restarts three times and SumiOS removes it. The emulator has neither deep sleep nor the flash's real modes.

`make build/host/test_s3_start` has the decision and the window on a clock of its own. `make build/host/test_s3_guest_page` goes from the keys through the shell to the flash: every refusal, `Esc` at every step, and a power cut at every write of a whole copy.

`make test-s3-apps` runs [the menu in QEMU](qemu/flow.c) twice. One run uses the primary's shortcut. The other scripts [the loader keyboard](qemu/menu.c), cancels a start and chooses the guest again with the RTC request cleared. It checks for a direct start, then Settings and the return to Files after removing the guest.

`make test-s3-ota` has the copy from B to A with the real loader.
