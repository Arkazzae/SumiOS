# Another firmware beside SumiOS

SumiOS can keep one other firmware for the ESP32-S3, the guest, in flash and start it when the owner asks. Power, the reset button and a reset by the USB host always open SumiOS. The loader knows nothing of it and has the same bytes as before.

There is no screen for it yet. What is here is the reader of the file, the plan of its place, the write, the way back and the start.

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

1. `s3_guest_open` leaves a word in `RTC_CNTL_STORE0_REG` and restarts.
2. The loader starts SumiOS as always. Its first code ([enter.c](enter.c)) sees the word before anything of the chip is set up.
3. It counts the start, tells the loader's counter that the restart was wanted, stops the watchdogs and jumps to the stage.
4. The [stage](stage.c) lies at `0x403D0000`, above all memory that ESP-IDF gives an application. It checks the record and the image's headers again, loads the RAM segments, maps constants and code, and calls the application on the stack that ESP-IDF's own second stage leaves.

The word has two uses, the request and the mark that a guest runs. After a restart by software, a watchdog or deep sleep the same way starts the guest again. A run shorter than about half a minute counts as a failed start, and the third in a row ends in SumiOS. `s3_guest_back` says why.

`RTC_CNTL_STORE0_REG` is the one that Espressif's `rom/rtc.h` lists as reserved. The other seven have a use there.

## Limits

- The guest can read and write all of flash, the saved Wi-Fi passwords included, and everything on the card. This is no sandbox.
- It sees one application partition, so its own update over the air fails.
- Data that it keeps in the first 256 bytes of slow RTC memory is lost in deep sleep: the loader uses them.
- Flash runs in the mode the ROM set up, DIO. A guest built for QIO that relies on its own second stage for it reads flash more slowly.

## Tests

`make build/host/test_s3_guest && build/host/test_s3_guest` makes its own images. It breaks their fields one by one and at random, cuts the power at every change of flash during the write and the removal, and goes through the decision at the start. `make test-s3-guest` starts a small guest ([qemu](qemu/)) in the emulator, through the real loader and with the product's flash code. The guest checks what it finds: its memory, its mapped pages and the unmapped ones, both caches, interrupts, the watchdogs and the second core. Then it restarts three times and SumiOS removes it. The emulator has neither deep sleep nor the flash's real modes.

`make test-s3-ota` has the copy from B to A with the real loader.
