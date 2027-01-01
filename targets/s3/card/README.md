# Native microSD storage

In the flash build made by `make s3-apps`, Settings, Update installs
`/SUMIOS.S3U`. The small launcher, which only [test sessions](../README.md#memory-and-controls)
and a board without packages have, does the same under System, C: choose
one of the two [signed updates](../update/README.md) with Left or Right.
`/SUMIOS.S3U` is a native system image for the inactive slot. Enter
checks it and I authorizes installation. This path is experimental and
has only been tested on virtual disks. The other option checks a `.update`
file saved as `/SUMIOS.UPD` and cannot install it. Esc cancels a read and
returns to System. G0 returns home. Both only read the card.

Apps on the card open from the launcher and search, see [Apps](#apps).
Apps can change files. Use a disposable test card until physical testing
and power-loss testing are complete.

[Voice notes](../README.md#voice-notes) use a private writer. The recording
starts in an unnamed cluster chain and is published only after the WAV
header and samples are on the card. The final directory lookup rejects
name collisions. Cancellation frees the chain on a live volume. A card
removed during a write or an interrupted power supply can leak clusters.

## Memory in Settings

[Memory](../../../docs/owner/keys.md#memory) reads the card through the file layer, counting the FAT in steps when the free count is unknown. A format takes exclusive control of the card and borrows the idle file table for two sectors and the state of the operation. [storage.c](storage.c) checks the card identity and capacity again before the first write. Each write is read back before the next, with no retry on a new card.

[format.c](format.c) creates one MBR partition starting at 1 MiB. Cards from 4 MiB to under 512 MiB get FAT16. From 512 MiB to 2 TiB they get FAT32. It writes the MBR last and remounts the volume before reporting success. This quick format can destroy files as soon as it starts. A power cut may leave an unusable volume. The SPI model in [test_storage.c](../tests/test_storage.c) covers both formats, a card swap and failed writes. Physical formatting remains untested.

## From the slot to the launcher

1. [SPI3](spi.c) uses CS on GPIO12, MOSI on 14, MISO on 39 with a pull-up
   and clock on 40. They share the rear connector. Keep it free during
   card access. The pins are idle until an explicit request. Mode 0 starts
   at 400 kHz and switches to 20 MHz for reads.
2. [SD](sd.c) supports SD v2 byte and block addressing and reads capacity
   from the CSD. It sends CRC7 on commands and verifies CRC16 for each
   block. Some cards leave the CRC7 inside the CSD and the CID empty, so
   only the end bit after it is checked. The scheduler retries activation
   and data tokens separately. Each data poll reads 16 bytes at once.
   If a token arrives before the last byte, the driver keeps the start
   of the payload and reads only the remaining bytes before the CRC.
   Card startup times out in 1.5 s, the data token in 100 ms and a stalled
   controller transaction in 2 ms. The driver asks the card before it
   counts the time, so a pause in the system does not fail a card that has
   answered meanwhile. A failed transfer releases CS and the shared pins.
   Only the USB drive asks for the CID, to know the card again.
3. [FAT](fat.c) accepts a FAT16 or FAT32 volume at sector zero or in the
   first supported primary MBR partition. Sectors are 512 bytes. It follows
   the active FAT and handles fragmented chains. For an update it looks for
   the short name in the root directory, in the first 256 sectors only.
   There is no exFAT or GPT support.
4. The [reader](read.c) passes the file to the update check in pieces.
   Removal, cancellation, invalid geometry and wrong contents all leave
   flash as it was.

## Apps

The launcher and search list every app in the apps partition and every
`.app` file in `/apps`, with their names in every language, group and
icon. The system has no list of its own: the
[library](../../../components/system/src/library.c) does this on
[native callbacks](apps.c). Only views such as Timer, Stopwatch and System
are built in, on the small launcher only. A partition with no apps starts that one, and an app can come
back from the card, over [USB](../transfer.md) or with an update.

- The library owns all 45 pages of the apps partition, in the format of
  `build/s3/boot/apps/apps.bin`.
  The last page holds the shelf, the index of `/apps`.
- The card is read when the launcher or search slides in: at most once a
  minute with a card and every 10 s without one. The read first offers
  `/apps/sumios-apps.list` and its `.sig` to the stored
  [list of official packages](../update/README.md#the-list-of-official-packages).
- An app runs if its SHA-256 and size are on the stored list under the id
  in its header, or in the table that the build adds: the id, size and SHA-256
  of each of its own packages and of every app version in
  `updates/sumios-apps.list`, 52 bytes a row in mapped flash. So a new system
  opens the versions that were installed before it, also with no list and no
  card. Only the [gate](../boot/catalog/gate.h) reads the table. Build
  with `S3_KNOWN=0` to leave it out. Any other app needs the
  [owner's word](#apps-from-outside-sumios). A copy with other bytes than
  those that may start is taken away again, so the right file can still be
  copied later. An app in flash goes that way only if it is damaged, or if
  the list names its very version with other bytes and nobody allowed it.
  One that a newer list has withdrawn stays until its update is there.
- Opening copies the file to flash, verifies every write and commits the
  header last, then maps up to four pages. The
  window is hashed again as it is mapped. Without the card, copied apps
  still open. When flash is full, an app whose exact file is still on the
  card makes room, the one opened longest ago first.
- Apps are written and removed only while no app is open. The library borrows the start
  of the app page for its work and keeps its state, 1,392 bytes, at the
  end. When something else used the page, the state is made again from
  flash and the shelf, which writes nothing.
- After each write the view's entry for the page is mapped again and an
  app window entry for it is left invalid until the next launch. A launch
  that shows the library's pages, or follows one, maps the whole view
  again. The cache's lines go with the ROM's `Cache_Invalidate_Addr`.
  Only the emulator has run this.
- The [Portal](../net/README.md#the-store) has the memory of the board while
  it is open, so the library lists nothing then. For its Store it lends the
  1,392 bytes for a moment (`s3_apps_lend`). It can take an app out of flash,
  which clears the first word of its header, and add one a sector at a time.
  These calls take official packages only, and nothing while an app is open.
  Until the last byte is in flash and the SHA-256 is on the official list,
  the new pages are no app, whatever is in them, and the old version stays.
  `s3_apps_newest` gives the version that the stored list offers. Unlike opening, adding
  makes no room by taking other apps away. [install.c](install.c) puts these
  calls and the file on the card together, for the Portal and for the
  [Store on the device](../svc/README.md#store).
- Apps share four notices on the launcher, by package id.
- An app may import any function of
  [exports.h](../../../sdk/exports.h), so the board's table has a slot
  for each. The VPN and the album picture come from the service layer.
  An image built without them, like the hid test session, gets calls that
  refuse, as with the service off
  ([absent.c](../boot/catalog/absent.c)).

The [host test](../tests/test_apps.c) runs the flash callbacks on the NOR
model, the gate and opening, eviction, installs from memory and a restart
without the card. It cuts the power at every change of flash while the
Portal's calls remove, add or update an app.
[The QEMU test](../../../tests/device/card_apps/native.c) does the same on
an emulated FAT16 card and checks that only the apps partition, the
official list and the settings change in flash. It also opens an app that
imports the VPN calls and the album picture. At the end it allows an app
from outside and starts again without the card: the app opens from flash,
is refused while the switch is off, and asks again once it is off the list.

## Data of an open app

An app can put data that it only reads into pages that no app uses, with
[`os_flash_start` and `os_flash_add`](../../../docs/reference/flash.md). It reads
them through the view that maps the whole partition anyway. `s3_apps_data_start`
and the calls around it in [apps.c](apps.c) are the whole of it. The loan is
12 bytes of RAM: where the next piece goes, what is left of this one, and a bit
for each page. Nothing in flash says that a page is lent. So after the app has
closed, a fault or a restart the pages are free, whatever is in them, and nothing
has to be repaired.

- **Free pages only.** A page is vacant when no package, no guest and not the
  shelf has it, which is read from flash before each piece. No app makes room
  for data, also not one whose file is on the card. With flash full of apps the
  answer is 0 bytes.
- **One at a time.** The first lent page closes the library: adding a package
  fails as if flash were full, and the calls that remove or open one do not run
  beside an open app. The Portal refuses them before that with its own answer,
  that an app is open. An install that is still going on when an app asks for
  pages is stopped, as it is when an app opens, and its pages are free
  again. So the app never waits, and the Portal's user tries again after it.
- **Wear.** The first piece of an open app starts at a random page among those
  that have the room, and the next ones behind it. Before that, the vacant pages
  are searched for the same first 4 KB with 16 zeros at the right distance: a
  page on the web often comes back with the same scripts. Nothing is noted
  for this. Nearly every sector differs in its first word, so it takes at most
  704 reads of flash and a few comparisons. From there on each sector is compared
  before it is erased, and stays as it is when it has these bytes. A piece with
  the same start that is different later is therefore written in the same place,
  only where it differs.
- **Time.** A sector of 4 KB takes 16 ms to erase and 8 ms to write on the
  device. Every write is read back. A place that did not keep the bytes stays
  lent until the app closes, so the next try goes elsewhere. The erase of a
  whole block, 43 ms for 64 KB, would save half of the time. It stops everything
  for that long, sound too, and needs code in RAM for which there is no room now.

Such data can come from the web, chosen by a stranger. It must not become an app,
and it must not pass for a newer version of one either, for which the library would
take the real one away. A package is known by its first word at the start of a
page, with a whole header behind it. None of these rules trusts the app, and
each holds at any moment the power goes:

1. Data with this word at the start of a page is refused, before that page is
   touched.
2. Of such a page the first word is written first, alone, when the rest of its
   sector is erased. A write that is cut off can leave any word there, but no
   header behind it.
3. An erase that is cut off can leave any word too. So `s3_apps_erase` first
   writes zeros over the bytes where a header would be, in every page that it
   erases, for data and for packages.

Behind these is the gate. What starts is hashed whole, and its SHA-256 is on the
official list or the owner's. Data in flash changes neither list, asks the
owner nothing and is never mapped as code by the system. An app from outside gets
nothing that it did not have before: it runs only after the owner's word, and then it
[reaches the whole device](../../../docs/architecture.md#apps) already.

[`test_apps_data.c`](../tests/test_apps_data.c) checks all this on the NOR model,
with a power cut at every write and erase, torn in several ways, and headers
behind first words that are one bit away from a package's. In QEMU the card's
test reads such data through the real view between two apps, and the
[large test package](../../../tests/device/large_app/large/app.c) writes it with
and without the arena.

## Apps from outside SumiOS

An app that is not official starts after two answers of its owner: the switch
in Settings, which is off at first, and Enter on a [page](../sideload.h) about
this exact build. Both are in [`permit.c`](permit.c), one value of the settings
store: a byte for the switch and the question, and the SHA-256 of at most 31
builds. They change together, outlast a power cut and go with a factory reset.
Apps share the system's memory, so this protects from accidents and not from a
hostile app.

- `permit_says` answers in this order: a reserved id, the switch, the list.
  Reserved are the ids whose apps get the owner's passwords and accounts, and
  `keyboard`, which types into a computer as if the owner did.
- **Without the question**, a second row in Settings that is there while the
  switch is on, `s3_sideload_answers` gives the yes of the page itself. The
  rest is the same: the build is hashed, gets on the list and goes off it if
  it did not get to flash. If there is no room, the version in flash opens.
  Reserved ids stay refused, and a build that would take the place of an
  official app in flash still asks. Only keys on the device change the row. No call
  for apps and no form of the Portal does, and turning the switch off and on
  brings the question back.
- **What an app saved belongs to its id**, not to one build: its values, its
  account and the owner's word on its servers, as long as it names the same
  ones. So the next build under that id has them, whoever made it. The page
  is where the owner can stop that. Without the question nothing says so at
  the start, unless the one in flash is official.
- **Before the copy** the library hashes the file on the card, up to 256 KB.
  Until the owner says yes, nothing is written and no app leaves flash. After
  the copy the bytes in flash are hashed again.
- **With the switch off or a reserved id** only a file whose id and size the
  official list names is copied. Any other is not read, and the version in
  flash opens if that one may start. When one is in flash, the library first
  hashes the card's file, so only an official build takes its place.
- **The word stays only if the build got to flash.** Without room or without
  the card, `permit_undo` puts the list back, so the build it was to replace
  still opens.
- **Never official.** The gate knows nothing of the list. The app asks for
  its servers on their own page, and `s3_apps_genuine` stays false. The Store
  offers the official version over an allowed build of the same id, whatever
  the versions say.
- Allowed builds stay in flash and on the list while the switch is off, and do
  not start.
- **A whole build in flash that is neither official nor allowed** gets there
  in three ways: a newer list has withdrawn an official version, the list
  names its version with other bytes, or 31 newer builds pushed an allowed one
  off the owner's list. With the switch on, the page asks about it and it stays.
  With the switch off it does not start, and it is taken away only if the list
  names its version with other bytes. A damaged one always goes.
- **An id that an official app has**, by the stored list or the table of the
  build, gets words of its own. An old version of that app and a build from
  somewhere else look the same here, so the device does not say where it came
  from. The page says that this version is not on the Store's list, and in
  place of a refusal over the switch or a reserved id comes `S3_APPS_UNLISTED`:
  "This version is not on the Store's list. Update it there."
- The question takes no memory of its own. The library leaves it in the work
  page that it was called with, and the page about it copies it from there.
- Settings lists the allowed builds, the ones in flash first. Removing one
  takes the app out of flash and then off the list. Its file on the card and
  what it saved stay.

[`test_permit.c`](../tests/test_permit.c) covers the list,
[`test_apps.c`](../tests/test_apps.c) each rule of the library with a power
cut at every write, and [`test_sideload.c`](../tests/test_sideload.c) the pages.

## Files in apps

The [SDK adapter](files.c) implements the [file and directory calls](../../../sdk/include/sumios/files.h)
without a runtime allocator. There are four shared file or directory handles.
The app releases all handles and the bus on exit. An I/O error invalidates
the mount. An old handle cannot access a replacement card. The scheduler
runs on a single stack, so synchronous calls delay other work. Applications
split long jobs across draw calls. A free space query can still scan the
entire active table if the FAT32 FSInfo hint is missing. The Portal asks
with `volume_space`, which counts a few sectors in each call and follows
the changes made meanwhile.

The system has a handle of its own for a [screenshot](../shot.c), in memory
that the screenshot lends to it (`s3_files_own`). The four of the app, its
last error and the Portal's files stay as they are meanwhile. The picture has
no name until its last byte is there, as an upload of the Portal.

The [name decoder](names.c) accepts the CP437 short names,
checks long-name order, padding and checksum, and converts UTF-16
surrogate pairs to UTF-8. Lookup folds ASCII and common Latin letters.
For other scripts use the stored case. Names longer than the 255-byte SDK
limit fall back to their short alias. The font has a smaller repertoire
than the filesystem. Root-level Chat, Link and VPN settings are excluded by
both their names and their aliases.

The [block driver](blocks.c) sends CMD24, checks the data response,
waits up to a second for programming, checks CMD13 status and reads back
the sector. Whole sectors of a scratch file that lie side by side go out
together, up to 32 with one CMD25, and are read back as well. Unpacking a web
page of 351 KB took 1.0 s instead of 1.6 s that way on a Cardputer. A file
with a name, folders and tables of links keep to one sector at a time. The [allocator](volume.c) respects the active FAT32 table or
compares mirrored sectors before writing the secondary copy and then the
primary. It invalidates the FSInfo count before allocation. On app exit
one write saves the count, if it is known, and the place where the next
search for a free cluster begins. A search starts there, or at the first
cluster when the sector has no valid signatures or the number is outside
the volume. Every link is checked before it is taken, so an old place
costs time and never a file. A search goes around the table once and is
not split: when the place is unknown or wrong, or the clusters behind it
are in use, it reads a sector for each 128 clusters it passes. The
[directory writer](directory.c) publishes long-name entries before the
short one. New files start empty. A writer builds a separate cluster
chain, fills forward seeks with zeroes and swaps the directory entry at
close. This needs enough free space for the new file, including a
complete copy when appending. The old chain is reclaimed after the swap.
An upload of the Portal has no name at all until its last byte is there
and then takes the name, or the place of the old file, in the same way.
A chain is freed with one write for each sector of the table, not for
each cluster.

The card has one owner at a time. `blocks_lend(true)` sets it aside for the
[USB drive](../usb/README.md#the-card-as-a-drive) and fails while the card is
started here or an update reader has reserved it. Until
`blocks_lend(false)`, every file call and both update readers end as
without a card and leave the bus alone. The next lookup then mounts the
card afresh, and old handles stay invalid. The table of open files is empty
meanwhile and serves the drive as memory.

These operations have no journal. Removal or power loss can leave lost
clusters, inconsistent mirrors or two names during a move. Removing or
replacing one of the two names keeps the file under the other. Inside one
folder a look at its other entries finds the second name. A move to another
folder marks both names in a reserved bit of their entries until the old one
is gone. A cut leaves the marks, and the clusters of a marked file are not
given back when it goes.

The mirrors are compared one sector at a time, just before a link in it
changes. A sector that differs keeps its links as they are. What needs one
of them fails, and new files take their clusters from the next sector that
is the same in both tables. Never rely on atomic sector writes on physical
media. Run a filesystem check after an interruption. There is no formatter
or repair utility in the firmware.

## Checks and references

`make test` exercises the SD wires, FAT chains, interrupted reads and
partial page writes. [File tests](../tests/test_files.c) cover both volume
types, a split long name, protected aliases, file modes, directory growth,
a move into a descendant, remounting and a simulated failure at each sector
program during replacement, renaming, removal and a new folder. They also
lend the card. [The QEMU test](../boot/README.md) runs the full
scheduler and uses the ROM flash driver with simulated SPI replies.
It cannot verify physical routing, waveforms, timing or hot removal.

See the [board wiring](../../../docs/hardware.md), the
[ESP32-S3 reference manual](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf)
for SPI and GPIO, the [SD physical layer specification](https://www.sdcard.org/cms/wp-content/themes/sdcard-org/dl.php?f=Part1_Physical_Layer_Simplified_Specification_Ver7.10.pdf#page=114),
[SPI write tokens](https://academy.cba.mit.edu/classes/networking_communications/SD/SD.pdf#page=246),
[SPI mode notes](https://elm-chan.org/docs/mmc/mmc_e.html), and the
[Microsoft FAT specification](https://www.scs.stanford.edu/~zyedidia/docs/_other/fat.pdf#page=14).
