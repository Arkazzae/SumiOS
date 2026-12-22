# Using SumiOS

[Po polsku](../pl/README.md)

SumiOS is being rebuilt to run without Espressif's development kit, and this guide is about that system. It is not ready for daily use: nobody has installed it on a Cardputer yet.

The published [releases](https://github.com/Arkazzae/SumiOS/releases) and the installer page hold the older system, up to 0.1.0-alpha.6. This guide does not describe it.

## What works

| Where it has run | What |
| --- | --- |
| On a Cardputer ADV, installed in its flash | Installing, with the backup it saves first, and starting |
| On a Cardputer ADV, started over USB into memory, with the installed system left alone | The picture on the screen with the small start screen, reading the battery and the motion sensor, detecting the memory card, the card as a [USB drive](usb.md#usb-drive) on a Mac |
| Only in tests on a computer or an emulator | Restoring a backup, apps, the home screen and Settings, the keys by hand, sound you can hear, the microphone, the infrared light, the USB Portal, the USB keyboard and mouse, updates, the clock over a restart |
| Not there yet | Wi-Fi, so no app gets anything from the internet and the clock has to be set by hand or by a computer. Bluetooth. Downloads of a ready system |

## Install

You need:

- an M5Stack Cardputer ADV with 8 MB of flash, not the older Cardputer
- a USB cable that carries data
- a computer with macOS or Linux and Python 3.9 or newer, or Windows with pyserial
- the installer, which you build yourself: see [Build and check offline](../../targets/s3/install.md#build-and-check-offline)
- a microSD card [formatted as FAT32](apps.md#prepare-the-card), for apps and files

Installing replaces everything on the device. It has worked on one Cardputer. Restoring has only run on a simulated chip. Do it only on a Cardputer you can afford to lose for a while. The installer saves the whole flash to a file first, and [that file brings the old system back](updates.md#back-up-and-restore).

Follow [Backup and installation](../../targets/s3/install.md#backup-and-installation).

## First start

The device starts with a small row of tools. Press `H` to set up the home screen:

<img src="../../tests/screens/first-hello-en.png" width="240" alt="The languages at the first start">

| Screen | What to do |
| --- | --- |
| **Hello** | Pick a language with `↑` `↓`, then press `Enter` |
| **Set the time** | `←` `→` pick a part, the digits or `↑` `↓` change it |
| **Time zone** | Pick a city in your time zone, or type its name |
| **Good to know** | Three keys to remember. Choose **Start** |

`Esc` goes one step back. You can change all of it later in **Settings**. The next start opens the home screen.

<img src="../../tests/screens/first-keys-en.png" width="240" alt="Good to know: G0 for home, Esc for one step back, letters to search">

The clock goes on over a restart of the system. After the power was off it shows no time. Then open the [USB Portal](usb.md#files-from-a-browser) on a computer, which brings its time, or set it in **Settings → Time → Date and time**. The city stays.

With **Settings → Time → Set automatically** on, the computer also corrects a clock that is wrong by more than two seconds. Turn it off to keep a time you set yourself.

## Pages

| Page | What it helps with |
| --- | --- |
| [Keys](keys.md) | All keys in tables to print |
| [Apps and the card](apps.md) | Preparing a card, adding and removing apps |
| [USB](usb.md) | The card as a drive, files from a browser, keyboard and mouse |
| [Updates and going back](updates.md) | A new version, a version that does not start, a backup |
| [When something does not work](troubleshooting.md) | What a message means and what to do |
