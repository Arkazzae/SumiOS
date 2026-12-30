# Using SumiOS

[Po polsku](../pl/README.md)

SumiOS is a system for the M5Stack Cardputer ADV. It is not ready for daily use: so far it runs on one Cardputer.

## What works

| Where it has run | What |
| --- | --- |
| On a Cardputer ADV, installed in its flash | Installing, with the backup it saves first, starting, the home screen and Settings, the keys, apps and their sound, the [USB Portal](usb.md#files-from-a-browser) on a Mac, the clock over a restart, [Wi-Fi](wifi.md) with a WPA2 password, the time from the internet, Weather, the [Store](apps.md#the-store) with a card in, an [update](updates.md) from the card, the card as a [USB drive](usb.md#usb-drive) on a Mac, [Bluetooth](bluetooth.md) as a keyboard for a Mac, [screenshots](apps.md#screenshots), the [PIN](lock.md), [notifications](keys.md#notifications), the [Portal over Wi-Fi](wifi.md#files-over-wi-fi) on a Mac |
| On a Cardputer ADV, started over USB into memory, with the installed system left alone | Reading the battery and the motion sensor, detecting the memory card |
| Only in tests on a computer or an emulator | Restoring a backup, the microphone, the infrared light, the USB keyboard and mouse, going back after a failed update, Wi-Fi in open and WPA3 networks, the other apps that use it, Bluetooth with other devices and as a mouse, [another firmware](firmware.md) beside SumiOS |
| Not there yet | System updates over Wi-Fi |

## Install

You need:

- an M5Stack Cardputer ADV with 8 MB of flash, not the older Cardputer
- a USB cable that carries data
- a computer with macOS or Linux and Python 3.9 or newer, or Windows with pyserial
- the installer, `sumios-…-install.pyz` from the newest [release](https://github.com/Arkazzae/SumiOS/releases)
- a microSD card [formatted as FAT32](apps.md#prepare-the-card), for apps and files

Installing replaces everything on the device. It has worked on one Cardputer. Restoring has only run on a simulated chip. Do it only on a Cardputer you can afford to lose for a while. The installer saves the whole flash to a file first, and [that file brings back what was there](updates.md#back-up-and-restore).

The commands are in the notes of the release, and [Backup and installation](../../targets/s3/install.md#backup-and-installation) explains each of them. The [installer page](https://arkazzae.github.io/SumiOS/) does it from Chrome or Edge, without a backup.

## First start

The first start goes through these screens:

<img src="../../tests/screens/first-hello-en.png" width="240" alt="The languages at the first start">

| Screen | What to do |
| --- | --- |
| **Hello** | Pick a language with `↑` `↓`, then press `Enter` |
| **Wi-Fi** | Pick your network and type its password, or choose **Continue without Wi-Fi** |
| **Set the time** | Only without Wi-Fi. `←` `→` pick a part, the digits or `↑` `↓` change it |
| **Time zone** | Pick a city in your time zone, or type its name |
| **Good to know** | Three keys to remember. Choose **Start** |

`Esc` goes one step back. You can change all of it later in **Settings**. After that, and at every later start, the home screen opens.

<img src="../../tests/screens/first-keys-en.png" width="240" alt="Good to know: G0 for home, Esc for one step back, letters to search">

The clock goes on over a restart of the system. After the power was off it shows no time until [Wi-Fi](wifi.md#the-time) brings it. Without Wi-Fi open the [USB Portal](usb.md#files-from-a-browser) on a computer, which brings its time, or set it in **Settings → Time → Date and time**. The city stays.

With **Settings → Time → Set automatically** on, the computer also corrects a clock that is wrong by more than two seconds. Turn it off to keep a time you set yourself.

## Pages

| Page | What it helps with |
| --- | --- |
| [Keys](keys.md) | All keys in tables to print |
| [Apps and the card](apps.md) | Preparing a card, adding and removing apps |
| [USB](usb.md) | The card as a drive, files from a browser, keyboard and mouse |
| [Wi-Fi](wifi.md) | Joining a network, when it is on, the time |
| [Bluetooth](bluetooth.md) | The Cardputer as a keyboard and mouse without a cable |
| [A PIN](lock.md) | Locking the screen, what a PIN protects, a forgotten one |
| [Updates and going back](updates.md) | A new version, a version that does not start, a backup |
| [Another firmware](firmware.md) | Installing one from the card, starting it, coming back |
| [When something does not work](troubleshooting.md) | What a message means and what to do |
