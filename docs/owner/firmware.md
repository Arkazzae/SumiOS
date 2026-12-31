# Another firmware

[Po polsku](../pl/firmware.md)

SumiOS can keep one other firmware for the ESP32-S3 in flash, beside itself, and start it when you ask. We tested the second firmware in the emulator and the menu itself in RAM on a Cardputer ADV.

SumiOS starts by default on power-up, a press of the reset button or a reset over USB.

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

<img src="../../tests/screens/boot-hint-en.png" width="240" alt="The SumiOS logo, progress bar and Esc shortcut for the boot menu">

Press `Esc` when you see **Boot menu** below the progress bar. If you have a [PIN](lock.md), enter it to see the menu. Use the arrows to choose a row and press `Enter` to open it.

<img src="../../tests/screens/boot-menu-en.png" width="240" alt="Boot menu with Other system selected">

- **SumiOS** opens the desktop. Pressing `Esc` in the boot menu does the same.
- **Other system** appears once a firmware is installed. While **Starting…** is on screen you have just under a second to press `Esc` to return to the menu. On a device without a PIN the firmware starts before the desktop loads, with no extra reset.
- **Files on SD** opens the firmware list, including `.bin` files in `/firmware`. You can open it even with your first file on the card. Opening the list installs nothing.
- **Settings** opens the SumiOS settings. Press `Esc` in the main settings page or in the file list to return to the boot menu.

You have 1.5 seconds to press `Esc`. If a second system is in memory or SumiOS has already seen a file on the card, you have 2 seconds and can also use `Enter` or `G0`. Without a key SumiOS starts. The boot menu returns to the desktop after 10 seconds of inactivity.

SumiOS skips this shortcut during initial setup and the trial start after an update. The new menu requires a loader installed over USB. An `.s3u` update keeps the existing loader. On older installations pressing `Esc` at the boot menu prompt still opens the firmware list.

## Come back

Once the other firmware is running it controls the keyboard. Press reset, or switch the Cardputer off and on. If the firmware stops three times in a row shortly after its start, SumiOS comes back by itself and says **SumiOS is back**.

## Remove it

In the firmware list pick the firmware in memory and press `Del`, then choose **Remove**. Its data goes too, and apps get the place back.

**Settings → Update** needs the same place. With a firmware in memory it shows **The second track is taken** and asks whether to remove it first.

## What does not work

- The firmware's own update over the air fails. Copy the new file to the card and install it here.
- What it saved goes when you remove or replace it.
- Encrypted files, files for other chips and files that are too large are refused, and the screen says why.
