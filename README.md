<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="brand/banner.png">
  <img src="brand/banner.webp" width="100%" alt="SumiOS. The letter O turns over like a card and becomes a timer, a sky, an album cover, a spirit level and a snake.">
</picture>

**An operating system for the [M5Stack Cardputer ADV](https://docs.m5stack.com/en/core/Cardputer-Adv), written in C.** Our own loader, scheduler, drivers, renderer and interface, with assembly in the loops that touch every pixel. Only the drivers of Wi-Fi and Bluetooth are Espressif's, which are closed. It builds with a plain cross compiler.

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="brand/cardputer.png">
  <img src="brand/cardputer.webp" width="100%" alt="A Cardputer ADV whose keys go down by themselves. A pasta timer is on its home screen. Enter opens the launcher, the arrows go to Games, Snake starts and eats four apples, and Esc goes back home.">
</picture>

> [!NOTE]
> **An early system.** It installs and starts on a Cardputer ADV, where little of it has been used yet. [What works](docs/owner/README.md#what-works) says what has run where.

It starts with six apps: Clock, Calculator, QR codes, Level, Keyboard and Mouse, and Snake. Get the other 43 apps in the [Store](docs/owner/apps.md), onto a microSD card or into flash. [Wi-Fi](docs/owner/wifi.md) brings the time, the weather, news and mail. The [Portal](docs/portal.md) shows the memory card in a browser over USB or Wi-Fi. SumiOS speaks English, French, German, Polish, Russian and Spanish.

## Screens

<table>
  <tr>
    <td width="33%" align="center"><img src="brand/screens/home.png" alt="Home with a song playing, in the colours of its cover"><br>Home with a song</td>
    <td width="33%" align="center"><img src="brand/screens/weather.png" alt="Home with the weather for the next hours"><br>Home with the weather</td>
    <td width="33%" align="center"><img src="brand/screens/launcher.png" alt="A row of app tiles with Games selected"><br>Launcher</td>
  </tr>
  <tr>
    <td width="33%" align="center"><img src="brand/screens/store.png" alt="The Store with AI Chat selected and four more apps below"><br>Store</td>
    <td width="33%" align="center"><img src="brand/screens/emulators.png" alt="Emulators with NES selected"><br>Emulators</td>
    <td width="33%" align="center"><img src="brand/screens/settings.png" alt="Settings with Wi-Fi selected"><br>Settings</td>
  </tr>
</table>

## What is different

- **Column streaming.** The panel refreshes from left to right, so a picture is sent in columns, behind the refresh. A full one takes 13 ms of the 17 ms between two refreshes. [How](docs/rendering.md)
- **Little memory.** The chip has 512 KB. System screens take 16 KB instead of 64, because they store only how white each pixel is.
- **Apps run from flash.** Their code is not copied to RAM. [How](docs/architecture.md#apps)
- **Updates undo themselves.** A new system gets one try. If it does not stay up for 20 seconds, the old one is back. Checked in the emulator. [How](targets/s3/update/README.md)

## Apps

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="brand/apps.png">
  <img src="brand/apps.webp" width="100%" alt="The Cardputer turns over like a card between five apps. Its keys play chords in Synth, it tilts while Level shows the angle, its keys steer a ship in a NES game, a swing casts the line in Fishing, and the arrows turn the dial in Radio.">
</picture>

[Game Boy](apps/gameboy) with Game Boy Color, [NES](apps/nes), [SNES](apps/snes), [PICO-8](apps/p8), [Sega 8-bit](apps/sms) and [PC Engine](apps/pce) play cartridges from the card and come with [six games of our own](games). [Passwords](targets/s3/app.md#passwords-and-2fa) keeps logins and 2FA codes. [Keyboard and Mouse](targets/s3/usb/README.md) works over USB and [Bluetooth](docs/owner/bluetooth.md).

<table>
  <tr>
    <td width="25%" align="center"><img src="brand/apps/weather.png" alt="5 degrees over a grey sea, rain from 17:00"><br>Weather</td>
    <td width="25%" align="center"><img src="brand/apps/clock.png" alt="The time in Warsaw, Tokyo and Chicago"><br>Clock</td>
    <td width="25%" align="center"><img src="brand/apps/notes.png" alt="A weekend list with the first item done"><br>Notes</td>
    <td width="25%" align="center"><img src="brand/apps/calculator.png" alt="103.33 times 1.23 is 127.0959"><br>Calculator</td>
  </tr>
  <tr>
    <td width="25%" align="center"><img src="brand/apps/snake.png" alt="A long snake and an apple, 25 points"><br>Snake</td>
    <td width="25%" align="center"><img src="brand/apps/calendar.png" alt="December 2026 with the days that have events"><br>Calendar</td>
    <td width="25%" align="center"><img src="brand/apps/reader.png" alt="A page of a book"><br>Reader</td>
    <td width="25%" align="center"><img src="brand/apps/paint.png" alt="A house, a heart and flowers"><br>Paint</td>
  </tr>
  <tr>
    <td width="25%" align="center"><img src="brand/apps/spectrum.png" alt="A4 at 442 Hz and the bars around it"><br>Spectrum</td>
    <td width="25%" align="center"><img src="brand/apps/gameboy.png" alt="Flux Flip, a game for the Game Boy"><br>Game Boy</td>
    <td width="25%" align="center"><img src="brand/apps/metronome.png" alt="120 beats a minute in 6/8"><br>Metronome</td>
    <td width="25%" align="center"><img src="brand/apps/qr.png" alt="A link and its QR code"><br>QR codes</td>
  </tr>
</table>

## Try it

**Install it** on a Cardputer ADV with [the installer](targets/s3/install.md) from the [releases](../../releases), which saves a backup first, or [from Chrome or Edge](https://arkazzae.github.io/SumiOS/), which does not. Both replace everything on the device.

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

**Write an app** in C: [from the clone to an app that runs](docs/first-app.md). Want to help? [Start here](CONTRIBUTING.md).

## Documents

[Your first app](docs/first-app.md), [App reference](docs/reference/README.md), [all pages by reader](docs/README.md). [Design](docs/design.md), [Rendering](docs/rendering.md), [Architecture](docs/architecture.md), [Apps and sources](docs/apps.md), [Versions and updates](docs/versioning.md), [Releases](docs/releasing.md), [Hardware](docs/hardware.md), [Brand](brand/README.md), [Changelog](CHANGELOG.md)

## Licence

[MIT](LICENSE). If you publish your own version, please give it its own name. The interface is set in [Inter](https://rsms.me/inter/) by Rasmus Andersson, the terminal in [Atkinson Hyperlegible Mono](https://www.brailleinstitute.org/freefont/) by the Braille Institute, with the Cyrillic of [JetBrains Mono](https://www.jetbrains.com/lp/mono/), all under the SIL Open Font License. The program the motion sensor needs at start is Bosch Sensortec's, under BSD-3-Clause. The certificate roots are Mozilla's, under the [MPL 2.0](LICENSES/Mozilla-CA-MPL-2.0.txt). A built system also holds Espressif's Wi-Fi libraries, published without their source under the Apache License 2.0, and wpa_supplicant, under a BSD licence. `make s3-bundle` collects these notices and the compiler's in `licences.txt`. The pictures of the Cardputer use [M5Stack's model](brand/README.md#the-device) of its case, under MIT. No connection with M5Stack.
