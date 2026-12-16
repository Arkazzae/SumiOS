<picture>
  <source media="(prefers-color-scheme: dark)" srcset="brand/wordmark-white.svg">
  <img src="brand/wordmark-black.svg" alt="CardOS" width="240">
</picture>

An operating system for the M5Stack Cardputer ADV, written from scratch in C.

The project is at the very beginning: hardware notes and design come first, and there is no firmware to flash yet.

## Goals

- **Smooth.** Every screen and transition is drawn by a renderer built for this panel, 240 × 135 pixels on SPI.
- **Readable.** Black and white, large type, one thing selected at a time.
- **Self-contained.** Drivers, renderer, interface and the official apps live in this repository.
- **Open.** Any GitHub repository can be added as a source of apps. There is no server and no account.
- **Keyboard first.** Everything is reachable from the 56 keys.

## Hardware

| Part | Cardputer ADV |
| --- | --- |
| Chip | ESP32-S3FN8, two cores at up to 240 MHz |
| Memory | 512 KB SRAM, no PSRAM, 8 MB flash |
| Display | 1.14" ST7789V2, 240 × 135 |
| Keyboard | 56 keys through a TCA8418 controller |
| Audio | ES8311 codec, speaker, microphone, headphone jack |
| Sensors | BMI270 motion sensor |
| Storage | microSD |

The original Cardputer uses a different keyboard circuit and audio chip and is not a target for now.

Pins, registers and the keyboard map are in [docs/hardware.md](docs/hardware.md).

## Documents

- [Design](docs/design.md): how the system looks and moves, and what apps are free to change
- [Rendering](docs/rendering.md): how the screen stays smooth
- [Architecture](docs/architecture.md): code layout, flash, updates, tasks and the order of work
- [Apps and sources](docs/apps.md): packages, the store and other people's apps
- [Hardware](docs/hardware.md): reference for the drivers

The name is set in [Inter](https://rsms.me/inter/) by Rasmus Andersson, under the SIL Open Font License.
