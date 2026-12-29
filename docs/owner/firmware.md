# Another firmware

[Po polsku](../pl/firmware.md)

SumiOS can keep one other firmware for the ESP32-S3 in flash, beside itself, and start it when you ask. So far this has only run in tests on a computer and in an emulator.

Power, the reset button and a computer that resets the Cardputer over USB always open SumiOS.

<img src="../../tests/screens/guest-list-en.png" width="240" alt="The boot menu: SumiOS, a firmware in memory and files on the card">

## Before you install one

- It takes over the whole device. It can read and write all of the flash, with the Wi-Fi passwords that SumiOS saved, and everything on the card. SumiOS cannot stop it. Install only what you trust.
- Only one fits at a time. Installing another one removes the first with its data.
- It takes the place of the next SumiOS update and some of the place for apps. Apps that have the same file on the card make room and come back from there.

## Install and start

1. Copy its `.bin` file to the folder `/firmware` on the [card](apps.md#prepare-the-card). It has to be made for the ESP32-S3: an application alone, or a whole flash image.
2. Open **Settings → Boot menu**, pick the file and press `Enter`. The first check changes nothing.
3. The screen says how much the file takes and how many apps make room. Choose **Install**. `Esc` stops it, and SumiOS stays as it is.
4. On **Ready to start** choose **Start**.

If you see **Restart first**, SumiOS has to move to its main place. Choose **Restart**. The page opens again by itself, about half a minute after the restart.

During the copy apps, the Portal and the USB drive have to be closed. Music stops.

## At every start

With a firmware in memory, or files in `/firmware`, SumiOS shows a bar for two seconds before the home screen. Press `Enter` or `G0` to open the boot menu. Without a key SumiOS starts, and the boot menu goes on to it after 10 seconds.

If a [PIN](lock.md) is set, type it after `Enter`. The boot menu opens once it was right.

## Come back

Press reset, or switch the Cardputer off and on. If the firmware stops three times in a row shortly after its start, SumiOS comes back by itself and says **SumiOS is back**.

## Remove it

In the boot menu pick the firmware in memory and press `Del`, then choose **Remove**. Its data goes too, and apps get the place back.

**Settings → Update** needs the same place. With a firmware in memory it shows **The second track is taken** and asks whether to remove it first.

## What does not work

- The firmware's own update over the air fails. Copy the new file to the card and install it here.
- What it saved goes when you remove or replace it.
- Encrypted files, files for other chips and files that are too large are refused, and the screen says why.
