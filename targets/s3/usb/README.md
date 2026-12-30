# Wired keyboard and mouse

The native package build includes the [Keyboard and Mouse app](../../../apps/keyboard/app.c).
The driver has been tested with a simulated USB host. Enumeration on a
physical Cardputer ADV, key timing, gyro direction and reconnection to
USB Serial/JTAG still need a device check. Bluetooth is unavailable.

## Controls

Opening the app leaves the serial connection alone. Press Ctrl+U to let
the computer see a keyboard and mouse. The [internal USB PHY](https://docs.espressif.com/projects/esp-iot-solution/en/latest/usb/usb_overview/usb_phy.html)
is shared. The serial port disappears while HID owns the pins. Stop any
serial tools first. Press Ctrl+U again or exit with Esc or G0 to return
to serial mode. A computer may assign the port a different name.

Tab cycles through four modes.

| Mode | Controls |
| --- | --- |
| Keyboard | Physical US key positions. Fn+Tab sends Tab. The computer's keyboard layout determines the resulting characters. |
| Mouse | Tilt or use the arrows. Space and Enter control the two buttons. W and S scroll. G toggles gyro input. |
| Slides | Left and Right change slides. Up and Down adjust the time limit. Space runs or pauses the timer. R resets it. |
| Shortcuts | Choose Copy, Paste, Undo or Select All with the arrows. Enter sends the corresponding Ctrl combination. |

## Driver

The [controller](otg.c) uses CPU accesses to the full-speed device
registers and packet FIFOs described in the [ESP32-S3 Technical Reference Manual, chapter 32](https://documentation.espressif.com/esp32-s3_technical_reference_manual_en.pdf#page=1227).
The board supplies [register access and delays](mmio.c). The driver saves
the pin routing, selects the internal PHY and waits 25 ms before attaching.
The [scheduler](../runtime.c) requests another poll after 1 ms while the
port is active. Drawing and other cooperative tasks can delay that poll.
When it comes too late, the computer has reset the bus and asked its first
question already. The driver then reads the receive FIFO empty and drops
what was in it, and the computer asks again. It must not flush that FIFO
while a packet is in it: measured on a board with a delay of 260 ms, the
controller took no request after that until its own reset.
The [USB Portal](../net/README.md) uses the same controller with a separate
[CDC-NCM function](ncm.c). Only one function can own the port at a time.

`otg_bulk_halt` stalls one of the two bulk endpoints or clears its stall
and starts again at DATA0. The other endpoint keeps its transfer, its stall
and its data toggle. A bus reset and a new configuration end both stalls.
Chapter 32 does not describe the stall bits. Their order follows the
[public TinyUSB driver](https://github.com/hathach/tinyusb/blob/master/src/portable/synopsys/dwc2/dcd_dwc2.c)
for the same controller. This has not run on a device yet.

The [HID implementation](hid.c) exposes one [HID 1.11](https://www.usb.org/sites/default/files/documents/hid1_11.pdf)
report interface. EP0 handles enumeration, configuration, idle periods,
report reads and the keyboard LED bits. Interrupt endpoint 0x81 carries
keyboard reports with ID 1 and relative mouse reports with ID 2. Idle
refresh retains the buttons and clears relative movement. The development
descriptor retains VID/PID `303a:4004` from the existing USB HID build.
Confirm product identifiers before distribution.

The app API accepts HID requests only from the foreground keyboard, and
keyboard reports from the official Sushi (`s3_app_sushi`, [app.h](../app.h)).
Packages run at system privilege. The caller check prevents accidental
use by another app and provides no isolation for untrusted code.
The [motion adapter](turn.c) shares the existing BMI270 session and
enables the gyro on demand. Tilt remains available during gyro startup.

On queue overflow the driver discards pending input and schedules two
release reports. For Sushi, which types a text, it refuses the new report
and keeps those that wait. On exit it allows the host up to 30 ms to collect
releases, disconnects, then waits 25 ms before restoring the saved
routing. The same happens when the screen locks (`s3_lock_moved`).
[File transfer](../transfer.md) waits for that handoff.

## USB drive

The [drive class](msc.c) shows the card to a computer as one removable
disk of 512-byte blocks, with VID/PID `303a:4002`. [The next
section](#the-card-as-a-drive) says who opens it. It knows nothing of FAT and reaches the card only through two
functions of its caller, which take one step at a time as `sd_read` and
`sd_write` do.

A WRITE is answered with "good" only after the card has its last block. A
block goes to the card only when all eight of its packets have arrived. A
block once begun always ends, also after a bus reset, a suspend or
`msc_finish`, and nothing else uses its buffer before that. There is no
write cache, and the drive says so.

### Commands

| Command | Answer |
| --- | --- |
| INQUIRY | Removable disk, SPC-2, and the pages 00, 80 and 83 |
| TEST UNIT READY, REQUEST SENSE | Fixed sense data of 18 bytes |
| READ CAPACITY (10) and (16), READ FORMAT CAPACITIES | The number of blocks |
| MODE SENSE (6) and (10) | Not write protected. Page 08 without a write cache, page 3F |
| READ (10), WRITE (10) | An address past the end fails before the card is touched |
| VERIFY (10) | Reads the blocks. Comparing with data is refused |
| SYNCHRONIZE CACHE (10) | Good once no block is in hand |
| PREVENT ALLOW, START STOP UNIT | Ejects, unless the computer has forbidden it |
| REPORT LUNS | One unit |

Everything else ends as an invalid command. READ and WRITE with 12 or 16
bytes are missing on purpose: the drivers below use them only for
addresses past 32 bits. After an eject or without the card every command
that needs it answers "medium not present".

An invalid wrapper stalls both endpoints until the reset recovery. If the
computer sends more data than a WRITE needs, the rest is taken and dropped.
A computer that clears endpoint 82 in the middle of data gets the same
stall, because neither side could tell which packet was lost.

### For the caller

* `MSC_ERROR` fails one block and the disk stays. `sd_read` and `sd_write`
  stop the card after any error, so the caller has to start it again
  before the next block, or return `MSC_GONE`.
* Two blocks of buffer are enough. One moves over USB while the card has
  the other. More did not save time in a calculation with a constant delay
  of the card.
* Lend the card first. `blocks_lend` refuses while the file layer or an
  update reader has it.
* To take the card back: `msc_finish`, `msc_step` until `msc_rested`,
  `msc_close`, 25 ms, `otg_release`, `sd_stop`, `blocks_lend(false)`. Go on
  with `msc_step` also after it has returned false.
* A long VERIFY gives no sign to the computer before it ends. 65,535 blocks
  take longer than the usual limit of 30 seconds.
* The vendor name in INQUIRY is `SumiOS`. T10 has not assigned it.

### Sources

* [Bulk-Only Transport 1.0](https://www.usb.org/sites/default/files/usbmassbulk_10.pdf):
  wrappers, reset recovery and the 13 cases of both sides disagreeing
* [Seagate SCSI Commands Reference, Rev. J](https://www.seagate.com/files/staticfiles/support/docs/manual/Interface%20manuals/100293068j.pdf)
  for SPC and SBC, and the T10 lists of
  [operation codes](https://www.t10.org/lists/op-num.txt) and
  [sense codes](https://www.t10.org/lists/asc-num.txt)
* [UFI Command Specification 1.0](https://www.usb.org/sites/default/files/usbmass-ufi10.pdf)
  for READ FORMAT CAPACITIES
* Linux: [scsiglue.c](https://github.com/torvalds/linux/blob/master/drivers/usb/storage/scsiglue.c),
  [transport.c](https://github.com/torvalds/linux/blob/master/drivers/usb/storage/transport.c) and
  [sd.c](https://github.com/torvalds/linux/blob/master/drivers/scsi/sd.c)
* macOS: [IOSCSIArchitectureModelFamily](https://github.com/apple-oss-distributions/IOSCSIArchitectureModelFamily)
* Windows: Microsoft's [sample class drivers](https://github.com/microsoft/Windows-driver-samples/tree/main/storage/class).
  The USB driver itself is closed. That it asks for READ FORMAT CAPACITIES, for the pages
  80 and 83 and for mode page 1C when a disk is plugged in, and in which order, is an
  assumption of the test.

### What is tested

The [drive test](../tests/test_msc.c) starts with an invalid wrapper, the
reset recovery and a normal command. It then runs the command sequences of
the three systems, the 13 cases, the limits of addresses, about 17,000 cuts at
every pass of eight commands, a card that fails or disappears at each step,
and 25,000 random commands. The [card in memory](../tests/msc_host.c) stops
the test when it is asked for a block that was not sent whole, when a
request changes while in hand, or when "good" arrives before the blocks.
The [FAT test](../tests/test_msc_fat.c) formats a FAT16 card and changes
files through the drive, mounts it with the system's own volume code, and
pulls the cable while a file is being added.

64 KB take 1,024 packets and at least 1,025 passes, because the controller
driver moves one packet a pass. At 50 microseconds a pass that would be
1.28 MB/s. A block over the 20 MHz SPI bus holds up its pass for about
0.2 ms. The card's own delay comes on top, because each block is a command.

The [test on a real board](../../../tests/device/drive/README.md) measured, with
a 32 GB FAT32 card and macOS: the disk is there about 2 seconds after the card
is lent, and mounted after another 13 to 33 seconds, in which macOS checks
the file system. 4 MB are written at 330 KB/s and read at 470 KB/s, the
Cardputer then reads the same bytes, and an eject brings the serial port back
within a second.

Open are Windows and Linux, the stalls on the real controller, and pulling
the card or the cable.

## The card as a drive

[drive.c](../drive.c) lends the memory card to a computer and takes it back.
The person at the device starts it from Settings. The computer cannot. It
then sees every file on the card, also those the system hides from apps:
accounts, the chat and the keys of the VPN. It has run in the installed
system on a real board, with macOS.

The card has one owner at a time. From `blocks_lend(true)` to
`blocks_lend(false)` every file call of the system ends as without a card
and leaves the bus alone. No app, Portal, transfer or song starts meanwhile.

Giving stops the player, waits up to two seconds for the keyboard, the
Portal, a transfer, the recorder, an update check, an open app and a save to
flash, closes all files, lends the card, starts it again and only then takes
the USB pins. A failure at any point takes the same way back as a normal end.

| End | What the screen is told |
| --- | --- |
| The computer ejects | `EJECTED`, 300 ms after its last command and at most 2 s after the eject |
| The person takes it, and nothing was being written | `EJECTED` |
| A WRITE had no answer yet, or the volume is now marked as not closed and was not before | `TORN` |
| USB fails after the computer has written something | `TORN` |
| USB fails before that | `FAILED`, `NO_USB` |
| The person takes it before it was lent | `OFF`, and the card is left alone |
| The card is gone, does not start again or is another one | `LOST` |

A sleeping computer and a pulled cable look the same. After three seconds
the state is `QUIET`, and nothing happens by itself. A bus reset ends nothing.

Taking back lets the block in hand end first. Then come the port, 25 ms, the
serial controller, the bus, the table of open files, the gate and a fresh
mount. "Not closed" is read from FAT entry 1, bits 15 and 14 on FAT16 and 27
and 26 on FAT32 ([Microsoft's specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)),
and from bit 0 of the state byte that Linux keeps in the boot sector, at 0x25
or 0x41 ([msdos_fs.h](https://github.com/torvalds/linux/blob/master/include/uapi/linux/msdos_fs.h),
[inode.c](https://github.com/torvalds/linux/blob/master/fs/fat/inode.c)).

A block the card refuses is tried once more after a new start of the card.
Then the computer gets a medium error and the drive goes on.

Another card must not get one byte, because the computer goes on writing by
the tables of the first. The drive reads the CID register, which every card
has for itself, before it takes the USB pins, and again after every new start
of the card, before the block is tried again. A card put in meanwhile takes no
read or write before such a start, so a swap always comes as an error first
([SD specification 3.01](https://www.cs.utexas.edu/~simon/378/resources/Part_1_Physical_Layer_Simplified_Specification_Ver_3.01_Final_100518.pdf),
5.2, 7.2.6 and 7.2.7). The same card pulled and put back goes on. A card that
does not give a CID with a good checksum is not lent.

The drive works in the memory of the table of open files, which is empty
while the card is lent (`s3_files_lend`). The serial number is 16 hex digits
of a SHA-256 over a label and the factory MAC. It hides the number from view,
but whoever knows the label can try all MACs of the maker.

While blocks move the scheduler runs the drive on every pass, otherwise
once a millisecond. A picture holds the port up for as long as it takes, at
least the 13 ms of the display's wire, so the drive asks for one at most
twice a second while the computer writes.

[The test](../tests/test_drive.c) runs the real file layer, card driver, USB
driver, player, transfer and account files against the models. A computer
marks the volume, writes a file and ejects, and one of twelve events
happens at every half pass of that. After each the pins are back, the gate
is open, the table is clear, a fresh mount works and every block that was
answered "good" is on the card.

## Tests

Run `make test-s3-host` for the [control, report and fault tests](../tests/test_hid.c).
The [USB model](../tests/usb_model.c) implements the register and FIFO
operations in memory. It never uses the computer's USB input stack.
The [bulk test](../tests/test_otg.c) adds the data toggles of the host. A
packet with the wrong one is acknowledged and dropped, as on the wire.

Run `make test-s3-apps` for the [interactive QEMU session](../boot/hid_session.c).
It opens the actual package, checks that the port stays in serial mode
until Ctrl+U, reads the device descriptor, configures the device and
checks a key press and release. It moves the mouse with the sensor
offline and exits with a button held. Both release reports and the
restored register values must match. The [bundle checks](../tests/test_bundle.py)
reject that test firmware. A separate [tour](../tour.c) compares the app
screens pixel for pixel with the host renderer via frame checksums.
