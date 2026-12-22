# Updates and going back

[Po polsku](../pl/updates.md)

An update replaces the system. Your settings, apps and the card stay. Nothing installs by itself.

## Update from the card

1. Download `sumios-<version>.update` from the [releases page](https://github.com/Arkazzae/SumiOS/releases).
2. Copy it to the root of the card, not into a folder.
3. Open **Settings → Update** and choose **Install now**.

## Update over Wi-Fi

Open **Settings → Update**. The device looks for a new version and shows what is in it. Choose **Install now**.

Once a day it looks by itself and shows the new version next to **Update**. Every version so far is a test version, so leave **Settings → This device → Test versions** on.

## While it installs

- The battery needs at least 20%.
- `Esc` stops it, and the old version stays.
- The device checks that the update is signed by SumiOS, then restarts.

The new version gets one try. It has to show the home screen within 20 seconds and then run for another 20. Do not switch the device off in that time. If the new version crashes, hangs or loses power, the previous one starts and says so:

<img src="../../tests/screens/update-did-not-start-en.png" width="240" alt="A dialog: Back on the previous version, because the new one did not start">

You can try the same version again with **Install it again**.

> Next release: the update file is `SUMIOS.S3U` in the root of the card. Open System, press `C`, then `I`. After **Press RST to try the update** press the reset button.

## If the system keeps stopping

[Install it again](README.md#install) over USB. This erases settings and the apps in flash. The card is left alone.

> Next release: after three stops in a row, each within a minute of the start, you see **The system stopped three times.** and five small tools that save nothing. Reset tries the normal system again.

## Go back to an older version

**Settings → Update** never offers an older version. Two ways work, and both need `esptool` on a computer:

- write the full image of the older release, which erases settings and apps in flash: `esptool write-flash 0 sumios-<version>-full.bin`
- [restore a backup](#back-up-and-restore) you made earlier

## Back up and restore

You need [Python](https://www.python.org/downloads/) and a command line. Install the tool once:

```sh
pip install esptool
```

Save everything that is in the device, whatever system it runs:

```sh
esptool read-flash 0 0x800000 backup.bin
```

Bring it back:

```sh
esptool write-flash 0 backup.bin
```

If the device is not found, hold `G0` while you plug it in. The backup holds your Wi-Fi passwords in a readable form, so keep it private. It does not hold the card: copy that on the computer.
