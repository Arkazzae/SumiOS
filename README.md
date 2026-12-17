<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="brand/banner.png">
  <img src="brand/banner.webp" width="100%" alt="CardOS. The letter O turns over like a card and becomes a timer, a sky, an album cover, a spirit level and a snake.">
</picture>

**An operating system for the [M5Stack Cardputer ADV](https://docs.m5stack.com/en/core/Cardputer-Adv), written from scratch in C.** Our own drivers, renderer, fonts and interface on ESP-IDF, with assembly in the loops that touch every pixel.

> [!NOTE]
> **Not ready to use yet.** It starts, draws, reads the keyboard and recovers from a broken update. There are no apps. The first version to install will be 0.1.0.

## Screens

Drawn by the code in this repository, pixel for pixel.

<table>
  <tr>
    <td width="33%" align="center"><img src="brand/screens/home-quiet.png" alt="Home: the date and a large clock"><br>Home</td>
    <td width="33%" align="center"><img src="brand/screens/home-timer.png" alt="Home with a pasta timer running, in its colours"><br>Home with a timer</td>
    <td width="33%" align="center"><img src="brand/screens/launcher.png" alt="A row of app tiles with Music selected"><br>Launcher</td>
  </tr>
  <tr>
    <td width="33%" align="center"><img src="brand/screens/search.png" alt="Search for mu, with three results"><br>Search</td>
    <td width="33%" align="center"><img src="brand/screens/settings.png" alt="A list of settings with Wi-Fi selected"><br>Settings</td>
    <td width="33%" align="center"><img src="brand/screens/stopped.png" alt="A dialog over an app: Snake stopped working"><br>Dialog over an app</td>
  </tr>
</table>

The system is black and white. Colour comes from the apps and from what is playing.

## What is different

| | |
| --- | --- |
| **No tearing** | The panel refreshes from left to right, so frames are sent in columns, just behind the refresh. 59.5 frames per second, as many as the panel shows. [How](docs/rendering.md) |
| **Little memory** | The chip has 512 KB. System screens take 16 KB instead of 64, because they store only how white each pixel is. |
| **Apps run from flash** | Their code is never copied to RAM. In a test on the device the same loop took 14,356 cycles in an app and 14,355 in the system, and an app that hung was stopped without a restart. [How](docs/architecture.md#running-installed-apps) |
| **Updates undo themselves** | A new version gets one try. If it crashes, hangs or shows nothing, the old one is back. Tested with four broken updates. [How](docs/versioning.md) |
| **Your repository is a store** | Planned: type `you/your-repository` on the device and your apps are in the store. No server, no account. [How](docs/apps.md) |

The numbers are [measured on a device](docs/hardware.md#10-measured-on-a-device).

## Where it is going

This is the design, not the firmware.

<p align="center">
  <img src="brand/demo.webp" width="800" alt="The clock is on screen. Space starts a song and the home screen fills with the colours of its cover. Enter opens the launcher, the arrows move to Music, and the icon grows into the player. Down shows the lyrics, Esc goes home.">
</p>

<table>
  <tr>
    <td width="25%" align="center"><img src="brand/apps/music.png" alt="Music player with a sunset cover"><br>Music</td>
    <td width="25%" align="center"><img src="brand/apps/weather.png" alt="Four degrees, rain until 18:00"><br>Weather</td>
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
    <td width="25%" align="center"><img src="brand/apps/store.png" alt="Store listing official apps and apps from ada/pocket-apps"><br>Store</td>
  </tr>
</table>

- [x] Start, update slots, screen, keyboard
- [x] Drawing, text, icons and the system screens
- [ ] The screens working together on the device. Now
- [ ] microSD, Wi-Fi, time, sleep
- [ ] First apps
- [ ] Store and updates over Wi-Fi

## Try it

Drawing and its tests run on any computer with `make` and a C compiler:

```sh
make test
```

The firmware needs [ESP-IDF 6.1.1](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/get-started/) and replaces what is on the device, so [save that first](CONTRIBUTING.md#building):

```sh
idf.py build flash monitor
```

Want to help? [Start here](CONTRIBUTING.md).

## Documents

[Design](docs/design.md), [Rendering](docs/rendering.md), [Architecture](docs/architecture.md), [Apps and sources](docs/apps.md), [Versions and updates](docs/versioning.md), [Releases](docs/releasing.md), [Hardware](docs/hardware.md), [Brand](brand/README.md), [Changelog](CHANGELOG.md)

## Licence

[MIT](LICENSE). If you publish your own version, please give it its own name. The interface is set in [Inter](https://rsms.me/inter/) by Rasmus Andersson, the terminal in [Atkinson Hyperlegible Mono](https://www.brailleinstitute.org/freefont/) by the Braille Institute, both under the SIL Open Font License. No connection with M5Stack.
