### Before you install

**Nobody has installed this system on a real Cardputer yet.** Installing, starting from flash, updating and restoring have run only on a simulated chip. Use a device you can afford to lose for a while.

It is for the M5Stack Cardputer ADV only. Installing replaces everything on the device: the system, the apps, what they saved and the settings. The microSD card is left alone, but take it out first.

Not there yet: Wi-Fi, so no app gets anything from the internet and the clock does not set itself, and Bluetooth. The clock does not survive a restart.

### Install with a backup

This needs Python 3.9 or newer, and pyserial on Windows. Compare the file with `SHA256SUMS` before you run it:

```sh
shasum -a 256 sumios-{version}-install.pyz
python3 -IBS sumios-{version}-install.pyz check
python3 -IBS sumios-{version}-install.pyz install PORT before.s3bak
```

`PORT` is the USB serial port of the Cardputer, such as `/dev/cu.usbmodem1101` or `/dev/ttyACM0`. If the device is not found, hold G0 while you plug it in. The installer reads the whole flash into `before.s3bak` and checks that file before it erases anything. The backup is not encrypted and can hold passwords, so keep it private. This brings the old system back:

```sh
python3 -IBS sumios-{version}-install.pyz restore PORT before.s3bak
```

### Install from the browser

[arkazzae.github.io/SumiOS](https://arkazzae.github.io/SumiOS/) installs the newest release in Chrome or Edge. It makes no backup.

### Update

`sumios-{version}.s3u` updates a device that already runs this system, not one with 0.1.0-alpha.6 or older. Copy it to the root of the microSD card as `SUMIOS.S3U`, open System, press C, then Enter to check the file and I to install it. The battery needs at least 20%. Settings and apps stay. After a reset the new version gets one try, and the old one starts again if it fails.

### Other files

- `sumios-{version}-full.bin`: the whole flash, as the browser page writes it
- `sumios-{version}.elf`: symbols for reading crash reports
- `system.json`: the description of the update file
- `sumios-{version}-licences.txt`: SumiOS is under the MIT licence and holds parts of others under their own licences, all in this file
