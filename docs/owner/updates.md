# Updates and going back

[Po polsku](../pl/updates.md)

SumiOS does not look for updates over the network. A newer version comes as a file on the card, or you [install it again](README.md#install) over USB. Add `--import-settings` to the `install` command to keep your settings.

## A signed update on the card

Each [release](https://github.com/Arkazzae/SumiOS/releases) has a signed file `sumios-….s3u`, which the system installs from the card into its second place in flash. Only the holder of the project's key can make one. The details are in [the update format](../../targets/s3/update/README.md). One Cardputer has gone from 0.1.0-alpha.7 to alpha.8 this way.

<img src="../../tests/screens/device-update-en.png" width="240" alt="The update page before it looks at the card">

1. Rename the file to `SUMIOS.S3U` and copy it to the card, outside any folder.
2. Open **Settings → Update** and press `Enter` for **Look for updates**. Music stops.
3. When it shows the new version, choose **Install now**. `Esc` stops it, and the old version stays.

- The battery needs at least 20%.
- It restarts by itself, and the new version gets one try. It has to draw its screen and then stay running for 20 seconds. If it does not, the previous one starts.

## If the system keeps stopping

After it stops three times in a row, a small rescue system starts and says **The system stopped three times.** Its changes last until the next reset. Install again over USB.

## Start over

**Settings → This device → Erase everything** clears the settings, the networks, the paired Bluetooth devices, the [PIN](lock.md) and what apps saved in the device. The card and the installed apps stay.

## Back up and restore

The backup is a copy of the whole flash, whatever system it holds. It can contain passwords, so keep it private. It does not hold the card: copy that on the computer.

Save it without changing anything, with the installer from the release:

```sh
python3 -IBS sumios-…-install.pyz backup PORT original.s3bak
```

Bring it back:

```sh
python3 -IBS sumios-…-install.pyz restore PORT original.s3bak
```

Put the version in the name of the file. `PORT` is the USB serial port of the Cardputer, such as `/dev/cu.usbmodem1101`. If the device is not found, hold `G0` while you reset it or plug it in. Restoring has only been tried on a simulated chip.
