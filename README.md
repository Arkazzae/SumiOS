![CardOS](brand/wordmark-black.svg)

An operating system for the M5Stack Cardputer ADV, written from scratch in C.

The project is at the very beginning: hardware notes and design come first, and there is no firmware to flash yet.

## Goals

- **Smooth.** Every screen and transition is drawn by a renderer built for this panel, 240 × 135 pixels on SPI.
- **Readable.** The system is black and white, with large type and one thing selected at a time. Colour belongs to apps and content.
- **Self-contained.** Drivers, renderer, interface and the official apps live in this repository.
- **Open.** Any GitHub repository can be added as a source of apps. There is no server and no account.
- **Keyboard first.** Everything is reachable from the 56 keys.

Pins, registers and the keyboard map are in [docs/hardware.md](docs/hardware.md).

## Documents

- [Design](docs/design.md): how the system looks and moves, and what apps are free to change
- [Rendering](docs/rendering.md): how the screen stays smooth
- [Architecture](docs/architecture.md): code layout, memory, flash, updates, tasks and the order of work
- [Apps and sources](docs/apps.md): packages, the store and other people's apps
- [Versions and updates](docs/versioning.md): what a version number promises and how the system updates itself
- [Hardware](docs/hardware.md): reference for the drivers

The name is set in [Inter](https://rsms.me/inter/) by Rasmus Andersson, under the SIL Open Font License.
