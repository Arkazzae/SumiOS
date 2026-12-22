# The card as a USB drive, on a real board

Does a real computer see the card in the Cardputer as a disk, does what it
writes arrive, and does the card come back? [drive.c](../../../targets/s3/drive.c),
the [USB class](../../../targets/s3/usb/README.md#usb-drive), the card driver and the
file layer are the system's. The rest of the system is not there, so nothing
draws or plays meanwhile. Everything runs from RAM. Nothing is written to
flash, and a reset puts the installed system back.

**Use a card without anything of value.** The image writes nothing to it, but
the computer does: macOS adds files of its own as soon as it sees a disk.

    sh tests/device/drive/build.sh
    python3 tests/device/drive/run.py PORT --look --expect-version V --expect-apps N
    python3 tests/device/drive/run.py PORT --expect-version V --expect-apps N
    python3 tests/device/drive/run.py PORT --pull --expect-version V --expect-apps N

* `--look` only reads the card and prints what is in its root, to make sure
  that it is the right one.
* Without a flag, the runner waits for a new USB disk that calls itself
  SumiOS and touches no other. It writes 4 MB of random bytes, reads them
  back, and ejects. The Cardputer then reads the file itself, and both
  SHA-256 have to agree. The drive has to end as `back`, `ejected`.
* `--pull` writes until you pull the cable. Leave the board's battery on,
  wait 15 seconds and plug it in again. The drive has to end as `torn` or
  `lost`, not as ejected.

The serial port is gone while the card is lent. The image keeps the first
requests of the computer, a count of each command and the drive's states,
and prints them when the port is back. It takes the card back by itself after
4 minutes, or after 30 seconds if the computer has read no block. If the
port does not come back, press reset.

The runner is for macOS, which may ask whether to allow a new accessory and
access to a removable disk.
