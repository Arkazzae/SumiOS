# Native USB transfer

The interactive **flash** image from `make s3-apps` has a single-request
file and package transfer screen. It speaks directly to the ESP32-S3
USB Serial/JTAG endpoint. It works without a network or a USB Ethernet
driver. Press P instead of U to pair a browser over the separate
[native USB Portal](net/README.md). 0.1.0-alpha.6 and the temporary
RAM diagnostic cannot accept these transfers.

This implementation is experimental. Use a test device with a backup
and a disposable FAT16 or FAT32 card. The separate [installer](install.md)
can import settings from a backup of 0.1.0-alpha.6. The USB endpoint has been
exercised on an ADV with a virtual disk.
Physical key confirmation, SD writes and installation from the interactive
flash build still need a separate hardware run.

## Use

Open Settings, Portal, One file from a script. The device
waits for one request for up to a minute. Close serial monitors and use
Python 3 (add pyserial on Windows). Replace PORT with the USB serial port. Run one
command per visit to the screen.

```sh
python3 tools/portal_usb/transfer.py PORT put local.txt /notes/Trip.txt
python3 tools/portal_usb/transfer.py PORT get /notes/Trip.txt copy.txt
python3 tools/portal_usb/transfer.py PORT app build/s3/boot/apps/level.app
python3 tools/portal_usb/transfer.py PORT app apps/level
```

With a folder, `app` builds the [package](../../tools/apps/build.py) first.

Check the direction, the path or app ID and the six digits on **both**
screens. Left and Right page through long names. Press Enter on the
device only when they match and you initiated the request. Esc declines
or cancels. G0 leaves immediately. A new request always needs a new
confirmation. If the last reply is lost, check the destination before
retrying. A completed write may already be visible.

- The PC never sends a reset or a command to accept a request. Use a
  trusted host, cable and physical connection. The comparison code
  helps spot an unintended request. It offers no encryption or peer
  authentication. There is no saved pairing or remote launch.
- Paths are absolute UTF-8, up to 255 bytes. Parent directories must
  exist. The portal's reserved roots and private configuration files
  are excluded. Font coverage is narrower than the filesystem.
- Both ends refuse to overwrite files. A download uses a temporary file
  and a hard link in the destination directory. The local filesystem
  must support hard links. An upload uses the [card writer](card/README.md)
  and publishes the name after the digest matches. A reset or physical
  removal can still leak clusters. FAT has no journal.
- An [official package](card/README.md#apps) is known by its ID, length and
  SHA-256. For any other the screen says "Not official: full access", and
  Enter also [allows that build](card/README.md#apps-from-outside-sumios).
  This needs the switch in Settings on and an ID that is not reserved. The code
  and Enter are there also when the owner has turned the question about new
  apps off. The build gets on the owner's list when all of its bytes are here
  and right, and goes off it again if it cannot be written.
- The [library](card/apps.h) writes the package to
  free pages of the apps partition and then drops another version of the
  same app. An app that is there already is not written again. Nothing
  else makes room: with too few free pages the transfer is refused. The
  package waits in the app page, so one of more than 64,144 bytes has to come from
  the card. No memory card is required. Use the launcher after a
  successful transfer.

## Protocol

Each frame is `SFT1`, one operation byte, a little-endian 32-bit value,
a little-endian 16-bit payload length, up to 1024 payload bytes and
CRC32 of the entire preceding frame in little-endian order. One request
has one reply. Replies set bit 7. A refusal uses operation 255, an error
number and no payload. See [the client](../../tools/portal_usb/transfer.py)
for the numbers. For an app, 9 means that apps from outside are off, 10 a
reserved ID, 11 no room and 12 another version of the app interface. 13 stands
in place of 9 and 10 when an official app has the ID: the Store has the right
package.

| Request | Value | Payload | Reply value and payload |
| --- | --- | --- | --- |
| 1 PUT, 2 GET or 3 APP | Size, zero for GET | 16-byte nonce, SHA-256 or 32 zeros for GET, name | Size, empty |
| 4 DATA | Current offset | Next nonempty chunk | Next offset, empty |
| 5 PULL | Current offset | Empty | Next offset, chunk |
| 6 FINISH | Exact length | Empty | Length, final SHA-256 |

The confirmation code is the first four bytes of SHA-256 of the offer
without its CRC, read as a little-endian integer modulo one million.
The host supplies a fresh nonce. The first 400 ms ignore Enter. Approval
expires after 60 s. A transfer times out after 10 s without progress.
The firmware processes one fragment per scheduler pass. SD and flash
operations can still hold up other tasks.

## Tests

`make test-s3-host` runs the real Python client against a sanitized
[C fixture](tests/transfer_bridge.c) with partial reads and writes, FAT32,
the library, the owner's list and the settings store. The [install
test](tests/test_transfer_apps.c) cuts the power at every change of flash
and lets each write fail. `make test-s3-apps` checks the [Xtensa
session](boot/transfer.c), including confirmation, refusal, installation,
launch and the exact flash contents across two boots. These tests do
not open a serial port.

To exercise the physical USB endpoint with the [RAM launcher](README.md#temporary-run),
close serial monitors and use a board that already boots SumiOS in slot A.
The optional version and app count arguments check the installed firmware
after the automatic reset.

```sh
python3 tests/device/transfer_ram/run.py PORT
```

This separate [probe](../../tests/device/transfer_ram/probe.c) accepts a
single compiled sequence of bytes. It rejects the first offer and simulates
the next two confirmations. Every request byte must match the test script
and every reply byte is checked before transmission. The fixture has a
FAT32 disk in RAM, no physical SPI driver and no package installer. The
QEMU suite replays the same exchange with fragmented I/O.

On an ADV the two directions each passed a 4,145-byte test including
the final SHA-256. The final DATA frame occupies exactly 64 bytes.
The round trip including the two confirmation delays took 1.173 seconds.
The USB runner verified the installed system after reset.
