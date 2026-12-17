<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="brand/banner.png">
  <img src="brand/banner.webp" width="100%" alt="CardOS. The letter O turns over like a card and becomes a timer, a sky, an album cover, a spirit level and a snake.">
</picture>

**An operating system for a computer the size of a bank card.**

The [M5Stack Cardputer ADV](https://docs.m5stack.com/en/core/Cardputer-Adv) has a one-inch screen, 56 very small keys and half a megabyte of memory. CardOS gives it large type, smooth movement and a home screen that takes its colours from whatever you are listening to.

> [!NOTE]
> **There is nothing to flash yet.** The design is done and the code has just begun. Every picture here is that design, drawn with the device's real pixels.

## A short tour

<p align="center">
  <img src="brand/demo.webp" width="800" alt="The clock is on screen. Space starts a song and the home screen fills with the colours of its cover. Enter opens the launcher, the arrows move to Music, and the icon grows into the player. Down shows the lyrics, Esc goes home.">
</p>

Space plays, Enter opens, the arrows move and Esc goes back. There is no touch screen and nothing to wait for: press a key in the middle of an animation and it simply changes direction.

The animation above is almost five times bigger than all the memory in the device.

## The system is black and white. The apps did not get the memo.

Menus, settings and dialogs stay out of the way in sixteen shades of grey. An app gets the whole screen and any colour it likes.

| | | |
| :---: | :---: | :---: |
| <img src="brand/apps/music.png" width="240" alt="Music player with a sunset cover"><br>**Music**<br>Paints the room in the colours of the cover. | <img src="brand/apps/weather.png" width="240" alt="Four degrees, rain until 18:00"><br>**Weather**<br>Knows when the rain stops. Cannot stop it. | <img src="brand/apps/clock.png" width="240" alt="Pasta timer, 4:32 left"><br>**Clock**<br>The whole screen is the progress bar. |
| <img src="brand/apps/level.png" width="240" alt="Zero degrees on green"><br>**Level**<br>Turns green at zero. The shelf is still your job. | <img src="brand/apps/snake.png" width="240" alt="A snake chasing an apple"><br>**Snake**<br>Obviously. | <img src="brand/apps/terminal.png" width="240" alt="Terminal running ls, ping and grep"><br>**Terminal**<br>For looking busy in a café. |
| <img src="brand/apps/recorder.png" width="240" alt="Recording for 1:24 on red"><br>**Recorder**<br>You will notice that it is recording. | <img src="brand/apps/remote.png" width="240" alt="Remote for the living room TV"><br>**Remote**<br>The TV never answers. It just obeys. | <img src="brand/apps/notes.png" width="240" alt="Weekend list with the first item done"><br>**Notes**<br>The bike light has been on this list for a while. |
| <img src="brand/apps/calculator.png" width="240" alt="103.33 times 1.23 is 127.10"><br>**Calculator**<br>Nobody installs a system for the calculator. Here it is anyway. | <img src="brand/apps/files.png" width="240" alt="microSD card with 18.2 GB free"><br>**Files**<br>It was the music that ate the card. | <img src="brand/apps/store.png" width="240" alt="Store listing official apps and apps from ada/pocket-apps"><br>**Store**<br>Ours, and anyone else's. |

## Your repository is the app store

Put an app in a GitHub repository. Anyone types `you/your-repository` on the device, and your apps appear in the store next to the official ones. There is no server, no account and no queue for approval. [How it works](docs/apps.md)

## Fitting it into 512 KB

A phone has about sixteen thousand times more memory. So:

- **The picture is sent sideways.** This panel refreshes from left to right, while nearly everyone sends it rows from top to bottom. That is why screens on this device tear. CardOS sends columns. [The whole story](docs/rendering.md)
- **The system counts in white.** It stores only how white each pixel is, which takes a quarter of the space. Over black that makes greys, over a cover it makes frosted glass.
- **A home screen background is 45 bytes.** Fifteen colours, blended while the picture is on its way to the panel.
- **A broken update undoes itself.** New versions go into a spare slot and get one try. If that fails, the old system is back after a restart. [Updates](docs/versioning.md)

It is all plain C on ESP-IDF, with our own drivers, renderer and interface, and assembly in the few loops that touch every pixel.

## Where it stands

- [x] The design: the whole system and the first twelve apps
- [x] The hardware notes: every pin, register and key, with sources
- [ ] **Drawing, with a simulator and tests on a computer.** Happening now
- [ ] Firmware that starts on the device and can undo a broken update
- [ ] Home, launcher, search and settings
- [ ] microSD, Wi-Fi, time and sleep
- [ ] The first apps
- [ ] The store and updates over Wi-Fi

The first version worth flashing will be **0.1.0**. Watch the releases to hear about it, and read the [changelog](CHANGELOG.md) for what is in it.

**Want to help?** If you have a Cardputer ADV, you already have what is missing most: a device to measure on. [Start here](CONTRIBUTING.md).

## Documents

| | |
| --- | --- |
| [Design](docs/design.md) | How the system looks and moves, and what apps are free to change |
| [Rendering](docs/rendering.md) | How the screen stays smooth |
| [Architecture](docs/architecture.md) | Code layout, memory, flash, tasks and the order of work |
| [Apps and sources](docs/apps.md) | Packages, the store and other people's apps |
| [Versions and updates](docs/versioning.md) | What a version number promises |
| [Hardware](docs/hardware.md) | Every pin, register and key, with sources |
| [Brand](brand/README.md) | The name, the header and how to use them |

## Thanks

The name and the interface are set in [Inter](https://rsms.me/inter/) by Rasmus Andersson, the terminal in [Atkinson Hyperlegible Mono](https://www.brailleinstitute.org/freefont/) by the Braille Institute, both under the SIL Open Font License. The icons and the album cover are ours.

CardOS is free under the [MIT licence](LICENSE). Take it apart, learn from it, build on it. If you publish your own version, please give it its own name.

It is a hobby project and has no connection with M5Stack.
