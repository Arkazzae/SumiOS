# Native microSD storage

In the flash build made by `make s3-apps`, open System, press C and choose
one of the [supported packages](../app.md) with Left or Right. Enter tries
to launch that package
from `/apps`. Esc cancels a read and returns to System. G0 returns home.
Use the exact `.app` from the same build. Files with the same size and a
different digest are skipped. Package loading only reads the card.
Apps can change files. Use a disposable test card until physical testing
and power-loss testing are complete.

The last two options handle [signed updates](../update/README.md).
`/SUMIOS.S3U` is a native system image for the inactive slot. Enter
checks it and I authorizes installation. This path is experimental and
has only been tested on virtual disks. The last option checks a release
file at `/SUMIOS.UPD` and cannot install it.

[Voice notes](../README.md#voice-notes) use a private writer. The recording
starts in an unnamed cluster chain and is published only after the WAV
header and samples are on the card. The final directory lookup rejects
name collisions. Cancellation frees the chain on a live volume. A card
removed during a write or an interrupted power supply can leak clusters.

## From the slot to the launcher

1. [SPI3](spi.c) uses CS on GPIO12, MOSI on 14, MISO on 39 with a pull-up
   and clock on 40. They share the rear connector. Keep it free during
   card access. The pins are idle until an explicit request. Mode 0 starts
   at 400 kHz and switches to 10 MHz for reads.
2. [SD](sd.c) supports SD v2 byte and block addressing and reads capacity
   from the CSD. It sends CRC7 on commands and verifies CRC16 for each
   block. The scheduler retries activation and data tokens separately.
   Card startup times out in 1.5 s, the data token in 100 ms and a stalled
   controller transaction in 2 ms. A failed transfer releases CS and the
   shared pins.
3. [FAT](fat.c) accepts a FAT16 or FAT32 volume at sector zero or in the
   first supported primary MBR partition. Sectors are 512 bytes. It follows
   the active FAT, handles fragmented chains, and looks for the short
   directory entries for `APPS` and the `APP` extension. Only the first
   256 sectors of each directory are searched. There is no exFAT or GPT support.
4. The [reader](read.c) checks the entire file against a SHA-256 digest
   built into the firmware. It borrows the inactive app state area, up to
   64 KiB. No flash write can happen during a read. Removal, cancellation,
   invalid geometry and wrong contents all leave the previous app intact.
5. The firmware reuses a matching installed package. If absent, the
   [cache](cache.c) can use only its own marked page at the end of the app
   partition. Each native slot ends with `S3CACHE1`, the size and eight
   SHA-256 words in little-endian order. The writer never erases a sector.
   It verifies every programmed page and commits the first word last.
   A retry can reuse bytes that already match. An incompatible partial
   write blocks that slot. Programming is synchronous after verification.
   Every launch, including a cache hit, checks the mapped flash again.

[The builder](../boot/catalog/bind.py) provisions those slots in
`build/s3/cardputer/with-apps/apps.bin`. Each pinned package occupies
its own tagged page from the start. Level keeps its page at `0x7f0000`
and QR at `0x7e0000`. Subsequent packages take descending pages in
declaration order. Other packages occupy the first pages in their
original order. The builder checks for overlap and never reserves a
second copy of an installed app. A provisioned page with only its tag
can receive the missing package from SD or [USB](../transfer.md).
The original `build/s3/boot/apps/apps.bin` remains byte-identical
to the release app partition built from the same sources. Neither disk
writes to a physical device during the build.

## Files in apps

The [SDK adapter](files.c) implements the [file and directory calls](../../../sdk/include/sumios/files.h)
without a runtime allocator. There are four shared file or directory handles.
The app releases all handles and the bus on exit. An I/O error invalidates
the mount. An old handle cannot access a replacement card. The scheduler
runs on a single stack, so synchronous calls delay other work. Applications
split long jobs across draw calls. A free space query can still scan the
entire active table if the FAT32 FSInfo hint is missing.

The [name decoder](names.c) accepts the same CP437 short names as the
release, checks long-name order, padding and checksum, and converts UTF-16
surrogate pairs to UTF-8. Lookup folds ASCII and common Latin letters.
For other scripts use the stored case. Names longer than the 255-byte SDK
limit fall back to their short alias. The font has a smaller repertoire
than the filesystem. Root-level Chat, Link and VPN settings are excluded by
both their names and their aliases.

The [block driver](blocks.c) sends CMD24, checks the data response, waits
up to a second for programming, checks CMD13 status and reads back the
sector. The [allocator](volume.c) respects the active FAT32 table or
compares mirrored sectors before writing the secondary copy and then the
primary. It invalidates FSInfo hints before allocation and writes a known
free count on app exit. The [directory writer](directory.c) publishes
long-name entries before the short one. New files start empty. A writer
builds a separate cluster chain, fills forward seeks with zeroes and swaps
the directory entry at close. This needs enough free space for the new
file, including a complete copy when appending. The old chain is reclaimed
after the swap.

These operations have no journal. Removal or power loss can leave lost
clusters, inconsistent mirrors or two names during a move. Never rely on
atomic sector writes on physical media. Run a filesystem check after an
interruption. There is no formatter or repair utility in the firmware.

## Checks and references

`make test` exercises the SD wires, FAT chains, interrupted reads and
partial page writes. [File tests](../tests/test_files.c) cover both volume
types, a split long name, protected aliases, file modes, directory growth,
a move into a descendant, remounting and a simulated failure at each sector
program during replacement. [The QEMU test](../boot/README.md) runs the full
scheduler and uses the ROM flash driver with simulated SPI replies.
It cannot verify physical routing, waveforms, timing or hot removal.

See the [board wiring](../../../docs/hardware.md), the
[ESP32-S3 reference manual](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf)
for SPI and GPIO, the [SD physical layer specification](https://www.sdcard.org/cms/wp-content/themes/sdcard-org/dl.php?f=Part1_Physical_Layer_Simplified_Specification_Ver7.10.pdf#page=114),
[SPI write tokens](https://academy.cba.mit.edu/classes/networking_communications/SD/SD.pdf#page=246),
[SPI mode notes](https://elm-chan.org/docs/mmc/mmc_e.html), and the
[Microsoft FAT specification](https://www.scs.stanford.edu/~zyedidia/docs/_other/fat.pdf#page=14).
