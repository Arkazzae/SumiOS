<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="brand/banner.png">
  <img src="brand/banner.webp" width="100%" alt="SumiOS. The letter O turns over like a card and becomes a timer, a sky, an album cover, a spirit level and a snake.">
</picture>

**An operating system for the [M5Stack Cardputer ADV](https://docs.m5stack.com/en/core/Cardputer-Adv), written in C.** Our own loader, scheduler, drivers, renderer and interface, with assembly in the loops that touch every pixel. Only the drivers of Wi-Fi and Bluetooth are Espressif's, which are closed. It builds with a plain cross compiler.

> [!NOTE]
> **An early system.** It installs and starts on a Cardputer ADV, where little of it has been used yet. [What works](docs/owner/README.md#what-works) says what has run where.

The [build](targets/s3/README.md#build-and-preview) starts with Clock, Calculator, QR codes, Level, Keyboard and mouse, and Snake. Get the other 36 apps as optional packages. The [Store](docs/owner/apps.md) lists published versions, including Flashcards, Map, Pedometer, Video and Wikipedia. The test tour opens 30 of 34 packages in a separate image. A separate test installs [Game Boy](apps/gameboy) and [SNES](apps/snes) from a virtual microSD card and runs programs from the card on both, plus [NES](apps/nes) and [PICO-8](apps/p8). Other apps include [Passwords and 2FA](targets/s3/app.md#passwords-and-2fa), [Keyboard and Mouse](targets/s3/usb/README.md) over USB or [Bluetooth](docs/owner/bluetooth.md) and a [Portal](docs/portal.md) that shows the memory card in a browser over the same cable. [Wi-Fi](docs/owner/wifi.md) brings the time and what Weather, News, Mail and other apps ask for. It speaks English, Polish and Russian.

## Screens

[Orbit Rush, Flux Flip, Glow Tide and Sky Post](games) come with the NES, Game Boy, PICO-8 and SNES emulators. Game Boy also plays Game Boy Color cartridges. Open Emulators and pick a console to play without a card.

<table>
  <tr>
    <td width="33%" align="center"><img src="brand/screens/home-quiet.png" alt="Home: the date and a large clock"><br>Home</td>
    <td width="33%" align="center"><img src="brand/screens/home-timer.png" alt="Home with a pasta timer running, in its colours"><br>Home with a timer</td>
    <td width="33%" align="center"><img src="brand/screens/launcher.png" alt="A row of app tiles with Music selected"><br>Launcher</td>
  </tr>
  <tr>
    <td width="33%" align="center"><img src="brand/screens/search.png" alt="Search for mu, with three results"><br>Search</td>
  </tr>
</table>

## What is different

- **Column streaming.** The panel refreshes from left to right, so a picture is sent in columns, behind the refresh. A full one takes 13 ms of the 17 ms between two refreshes. [How](docs/rendering.md)
- **Little memory.** The chip has 512 KB. System screens take 16 KB instead of 64, because they store only how white each pixel is.
- **Apps run from flash.** Their code is not copied to RAM. [How](docs/architecture.md#apps)
- **Updates undo themselves.** A new system gets one try. If it does not stay up for 20 seconds, the old one is back. Checked in the emulator. [How](targets/s3/update/README.md)

## Apps

<p align="center">
  <img src="brand/demo.webp" width="800" alt="The clock is on screen. Space starts a song and the home screen fills with the colours of its cover. Enter opens the launcher, the arrows move to Music, and the icon grows into the player. Down shows the lyrics, Esc goes home.">
</p>

<table>
  <tr>
    <td width="25%" align="center"><img src="brand/apps/music.png" alt="Music player with a sunset cover"><br>Music</td>
    <td width="25%" align="center"><img src="brand/apps/clock.png" alt="Pasta timer, 4:32 left"><br>Clock</td>
    <td width="25%" align="center"><img src="brand/apps/notes.png" alt="Weekend list with the first item done"><br>Notes</td>
  </tr>
  <tr>
    <td width="25%" align="center"><img src="brand/apps/recorder.png" alt="Recording for 1:24 on red"><br>Recorder</td>
    <td width="25%" align="center"><img src="brand/apps/remote.png" alt="Remote for the living room TV"><br>Remote</td>
    <td width="25%" align="center"><img src="brand/apps/terminal.png" alt="Terminal running ls, ping and grep"><br>Terminal</td>
    <td width="25%" align="center"><img src="brand/apps/files.png" alt="microSD card with 18.2 GB free"><br>Files</td>
  </tr>
  <tr>
    <td width="25%" align="center"><img src="brand/apps/calculator.png" alt="103.33 times 1.23 is 127.10"><br>Calculator</td>
    <td width="25%" align="center"><img src="brand/apps/level.png" alt="Zero degrees on green"><br>Level</td>
    <td width="25%" align="center"><img src="brand/apps/snake.png" alt="A snake chasing an apple"><br>Snake</td>
  </tr>
</table>


## Try it

The apps run in a browser, with `make`, a C compiler and Node 20:

```sh
make sim APP=snake
```

To build the system you need [Xtensa GCC 15.2](targets/s3/README.md#build-and-preview), a host C compiler and Python 3.9.

```sh
make s3         # the desktop with the built-in tools
make s3-apps    # with microSD storage and six preinstalled apps
```

The first build fetches Espressif's Wi-Fi libraries, which are [not in this repository](targets/s3/vendor/README.md#the-libraries).

[The installer](targets/s3/install.md) writes it to a Cardputer and replaces everything on it, after saving a backup. So far it has done so on one Cardputer ADV. A ready one is in the [releases](../../releases).

**Write an app** in C: [from the clone to an app that runs](docs/first-app.md). Want to help? [Start here](CONTRIBUTING.md).

## Documents

[Your first app](docs/first-app.md), [App reference](docs/reference/README.md), [all pages by reader](docs/README.md). [Design](docs/design.md), [Rendering](docs/rendering.md), [Architecture](docs/architecture.md), [Apps and sources](docs/apps.md), [Versions and updates](docs/versioning.md), [Releases](docs/releasing.md), [Hardware](docs/hardware.md), [Brand](brand/README.md), [Changelog](CHANGELOG.md)

## Licence

[MIT](LICENSE). If you publish your own version, please give it its own name. The interface is set in [Inter](https://rsms.me/inter/) by Rasmus Andersson, the terminal in [Atkinson Hyperlegible Mono](https://www.brailleinstitute.org/freefont/) by the Braille Institute, with the Cyrillic of [JetBrains Mono](https://www.jetbrains.com/lp/mono/), all under the SIL Open Font License. The program the motion sensor needs at start is Bosch Sensortec's, under BSD-3-Clause. The certificate roots are Mozilla's, under the [MPL 2.0](LICENSES/Mozilla-CA-MPL-2.0.txt). A built system also holds Espressif's Wi-Fi libraries, published without their source under the Apache License 2.0, and wpa_supplicant, under a BSD licence. `make s3-bundle` collects these notices and the compiler's in `licences.txt`. No connection with M5Stack.
