# Native first installation and recovery

**Experimental, full flash replacement.** The installer has worked on one
Cardputer ADV. Restoring a backup has only run on a simulated chip. Use a
[Cardputer ADV](https://docs.m5stack.com/en/core/Cardputer-Adv)
with the ESP32-S3FN8 and 8 MiB of flash that you can afford to lose for a
while. The system has [Wi-Fi](../../docs/owner/wifi.md) and
[Bluetooth](../../docs/owner/bluetooth.md), and includes an experimental [USB file Portal](net/README.md).
Keep a second copy of any important data. Remove the microSD
card and close other serial tools.

A [release](https://github.com/Arkazzae/SumiOS/releases) has the same installer as
`sumios-<version>-install.pyz`. Use that name in the commands below.

## Build and check offline

From the repository root with the [native prerequisites](README.md#build-and-preview)
on PATH, run the following commands. No board is needed.

```sh
make s3-factory
python3 -IBS build/s3/sumios-s3-install.pyz check
```

The build produces two unsigned development files under `build/s3`.
The image has every app of the repository in the apps partition.
A [native A/B update](update/README.md) replaces the system and leaves
that partition as it is. Builds from before the [app library](card/README.md#apps)
kept apps in fixed slots, and their loader refuses the new updates:
install this image over them.
Keep a backup of the flash and use a spare microSD card.
The [factory archive](boot/bundle.py) contains the interactive image,
partition table, rescue, apps, manifest, notices and checksums.
The [installer](../../tools/release/installer.py) embeds the same verified
8 MiB image, layout and Python tools in `sumios-s3-install.pyz`. Copy just
that file to the installation computer. macOS and Linux need Python 3.9+
with no extra packages. On Windows, install pyserial and omit `-S` to
make installed packages available.

Use a trusted build. Compare the SHA-256 of the entire installer with the
value from the build machine **before running it**. For example, on macOS
use `shasum -a 256 sumios-s3-install.pyz`. The `check` command prints the
digest of the embedded firmware. A matching internal checksum alone cannot
authenticate an executable.

## Backup and installation

Replace PORT with the USB Serial/JTAG port, for example
`/dev/cu.usbmodem12301` or `/dev/ttyACM0`. Use a private local directory
on a filesystem that supports hard links. Backups are **unencrypted** and
can include Wi-Fi credentials, notes, account data and private keys. Do
not publish them or include them in a bug report.

To save a full backup without writing flash, run the following command.
The device reboots afterwards.

```sh
python3 -IBS sumios-s3-install.pyz backup PORT original.s3bak
```

The next command **replaces all firmware, apps and settings**. It always
takes a fresh backup in the same ROM session. Give it a new filename.
With no options the device starts with empty native settings.

```sh
python3 -IBS sumios-s3-install.pyz install PORT before-install.s3bak
```

To import preferences from SumiOS and opt in to Level's saved values, use
this form instead. Repeat `--app` only for apps whose private data you want
to carry over. The [converter](README.md#convert-a-settings-backup) stops
before erasure if an import fails. With an existing native settings volume,
`--import-settings` alone retains the whole volume verbatim.

```sh
python3 -IBS sumios-s3-install.pyz install PORT before-install.s3bak --import-settings --app level
```

From a source checkout, `python3 tools/s3_install.py` accepts the same
commands. For `install` and `check`, also supply the path to
`sumios-s3-factory.zip` and `--sha256` followed by the trusted digest of
that archive. The QEMU archive has a different format and is rejected.

## Recovery

If a cable disconnects or power fails, the device may no longer boot.
The ROM remains the recovery path. Reconnect USB. If necessary hold G0
during reset to enter download mode. Use the same board and a known
good backup. **Restore overwrites the entire current flash.** Keep the
backup until normal startup and your data have been checked.

```sh
python3 -IBS sumios-s3-install.pyz restore PORT before-install.s3bak
```

## Checks and limits

- The [driver](../../tools/s3_serial.py) speaks the
  [ESP32-S3 ROM protocol](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/serial-protocol.html).
  It rejects protected configurations. It reads the factory MAC and
  [embedded flash capacity](https://github.com/espressif/esp-idf/blob/master/components/efuse/esp32s3/esp_efuse_table.csv)
  from read-only registers. Those fields identify the chip and its capacity.
  The operator must select the correct board.
- The [installer](../../tools/s3_install.py) reads all 8 MiB in 64-byte
  ROM requests. This can take several minutes. It checks the ROM digest,
  writes a chip-bound backup with SHA-256, syncs and rereads it before
  the first erase. The backup hash detects corruption. Protect the file
  from modification and disclosure.
- Changed sectors are grouped within 64 KiB boundaries. The table and
  loader come last, finishing with sector zero. Each write and the entire
  image are checked with the ROM MD5 command for transport errors.
  After installation the tool also waits for the desktop's USB startup
  marker. A timeout or rescue boot leaves startup unconfirmed. Restore
  checks the flash contents and resets without assuming a firmware type.
  This first installation is not atomic. After a write failure the tool
  avoids intentionally starting the partial image. Recovery does not
  require a readable loader or partition table.
- `make test-s3-host` exercises the [serial transport](../../tests/test_s3_tty.py)
  and [recovery](../../tests/test_s3_install.py). `make test-s3-apps`
  adds [end-to-end tests](../../tests/test_s3_factory.py) with the actual
  board build, a ROM model, disposable QEMU disks and an isolated zipapp.
  [Signed A/B updates](update/README.md) are a separate operation for
  an already installed native system.
