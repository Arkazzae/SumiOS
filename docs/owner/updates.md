# Updates and going back

[Po polsku](../pl/updates.md)

No updates are published for this system, and it cannot look for one. A newer version comes the way the first one did: build it and [install it](README.md#install). Add `--import-settings` to the `install` command to keep your settings.

## A signed update on the card

The system can install a signed file `SUMIOS.S3U` from the card into its second place in flash. Only the holder of the project's key can make one. The steps are in [the update format](../../targets/s3/update/README.md). It has run only on a simulated chip.

<img src="../../tests/screens/device-update-en.png" width="240" alt="The update page before it looks at the card">

1. Copy `SUMIOS.S3U` to the card, outside any folder.
2. Open **Settings → Update** and press `Enter` for **Look for updates**. Music stops.
3. When it shows the new version, choose **Install now**. `Esc` stops it, and the old version stays.

- The battery needs at least 20%.
- It restarts by itself, and the new version gets one try. It has to draw its screen and then stay running for 20 seconds. If it does not, the previous one starts.

## If the system keeps stopping

After it stops three times in a row, a small rescue system starts and says **The system stopped three times.** Its changes last until the next reset. Install again over USB.

## Start over

**Settings → This device → Erase everything** clears the settings and what apps saved in the device. The card and the installed apps stay.

## Back up and restore

The backup is a copy of the whole flash, whatever system it holds. It can contain passwords, so keep it private. It does not hold the card: copy that on the computer.

Save it without changing anything, with the installer you built:

```sh
python3 -IBS sumios-s3-install.pyz backup PORT original.s3bak
```

Bring it back:

```sh
python3 -IBS sumios-s3-install.pyz restore PORT original.s3bak
```

`PORT` is the USB serial port of the Cardputer, such as `/dev/cu.usbmodem1101`. If the device is not found, hold `G0` while you reset it or plug it in. Restoring has only been tried on a simulated chip.
