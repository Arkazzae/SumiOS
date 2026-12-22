### Before you install

It is for the M5Stack Cardputer ADV only. So far it runs on one, so use a device you can afford to lose for a while. [What works](https://github.com/Arkazzae/SumiOS/blob/main/docs/owner/README.md#what-works) says what has run on it.

Installing replaces everything on the device: the system, the apps, what they saved and the settings. The microSD card is left alone, but take it out first.

This version has no Wi-Fi and no Bluetooth yet, so apps that need the internet cannot fetch anything. You set the clock by hand, or open the USB Portal on a computer.

### Install with a backup

This needs Python 3.9 or newer, and pyserial on Windows. Compare the file with `SHA256SUMS` before you run it:

```sh
shasum -a 256 sumios-{version}-install.pyz
python3 -IBS sumios-{version}-install.pyz check
python3 -IBS sumios-{version}-install.pyz install PORT before.s3bak
```

`PORT` is the USB serial port of the Cardputer, such as `/dev/cu.usbmodem1101` or `/dev/ttyACM0`. If the device is not found, hold G0 while you plug it in. On Windows, leave the `S` out of `-IBS`. The installer reads the whole flash into `before.s3bak` and checks that file before it erases anything. The backup is not encrypted and can hold passwords, so keep it private. This brings back what was on the device:

```sh
python3 -IBS sumios-{version}-install.pyz restore PORT before.s3bak
```

### Install from the browser

[arkazzae.github.io/SumiOS](https://arkazzae.github.io/SumiOS/) installs the newest release in Chrome or Edge. It makes no backup.

### Update

Install the whole system once, as above. After that, a `.s3u` file of a newer version updates it and keeps settings and apps. Copy the file to the root of the microSD card as `SUMIOS.S3U`, open Settings → Update, look for updates and choose Install now. The battery needs at least 20%. The device restarts by itself, and the new version gets one try: the one before starts again if it fails.

### Other files

- `sumios-{version}-full.bin`: the whole flash, as the browser page writes it
- `sumios-{version}.s3u`: the update file
- `sumios-{version}.elf`: symbols for reading crash reports
- `system.json`: the description of the update file
- `sumios-{version}-licences.txt`: SumiOS is under the MIT licence and holds parts of others under their own licences, all in this file
